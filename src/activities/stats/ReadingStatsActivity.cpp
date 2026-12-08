#include "ReadingStatsActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
bool rectContains(const Rect& r, int x, int y) {
  return r.width > 0 && r.height > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

uint8_t peakHourForDay(const DailyReadingStat& d) {
  uint8_t best = 255;
  uint16_t bestVal = 0;
  for (int h = 0; h < 24; ++h) {
    if (d.hours[h] > bestVal) {
      bestVal = d.hours[h];
      best = static_cast<uint8_t>(h);
    }
  }
  return best;
}
}  // namespace

void ReadingStatsActivity::formatDuration(const uint32_t secs, char* buf, const size_t size) {
  const uint32_t totalMins = (secs + 30) / 60;
  if (totalMins < 60) {
    snprintf(buf, size, "%lu min", static_cast<unsigned long>(totalMins));
  } else {
    const uint32_t h = totalMins / 60;
    const uint32_t m = totalMins % 60;
    snprintf(buf, size, "%luh %02lum", static_cast<unsigned long>(h), static_cast<unsigned long>(m));
  }
}

const char* ReadingStatsActivity::weekdayLabel(const int monday0) {
  static constexpr StrId KEYS[7] = {StrId::STR_STATS_MON, StrId::STR_STATS_TUE, StrId::STR_STATS_WED,
                                    StrId::STR_STATS_THU, StrId::STR_STATS_FRI, StrId::STR_STATS_SAT,
                                    StrId::STR_STATS_SUN};
  return I18n::getInstance().get(KEYS[std::clamp(monday0, 0, 6)]);
}

void ReadingStatsActivity::reloadData() {
  READING_STATS.load();
  summary = READING_STATS.computeSummary();
  daysDesc = READING_STATS.days();
  std::reverse(daysDesc.begin(), daysDesc.end());
  books = READING_STATS.books();
  scrollOffset = 0;
}

void ReadingStatsActivity::onEnter() {
  Activity::onEnter();
  reloadData();
  requestUpdate();
}

void ReadingStatsActivity::switchTab(const Tab next) {
  if (activeTab == next) return;
  activeTab = next;
  scrollOffset = 0;
  requestUpdate();
}

void ReadingStatsActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    activityManager.goHome(HomeMenuItem::STATS);
    return;
  }

  // Touch taps on tabs and sub-toggles
  int tx = 0, ty = 0;
  if (mappedInput.wasScreenTapped(tx, ty)) {
    for (int i = 0; i < 3; ++i) {
      if (rectContains(tabRects[i], tx, ty)) {
        haptic_feedback::touchAction();
        switchTab(static_cast<Tab>(i));
        return;
      }
    }
    if (hasSubToggle) {
      if (rectContains(subToggleRects[0], tx, ty)) {
        haptic_feedback::touchAction();
        if (activeTab == Tab::Hours && hoursLast7d) {
          hoursLast7d = false;
          requestUpdate();
        } else if (activeTab == Tab::History && historyBooks) {
          historyBooks = false;
          scrollOffset = 0;
          requestUpdate();
        }
        return;
      }
      if (rectContains(subToggleRects[1], tx, ty)) {
        haptic_feedback::touchAction();
        if (activeTab == Tab::Hours && !hoursLast7d) {
          hoursLast7d = true;
          requestUpdate();
        } else if (activeTab == Tab::History && !historyBooks) {
          historyBooks = true;
          scrollOffset = 0;
          requestUpdate();
        }
        return;
      }
    }
  }

  // Swipe navigation
  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Left) {
    const int next = (static_cast<int>(activeTab) + 1) % 3;
    switchTab(static_cast<Tab>(next));
    return;
  }
  if (swipe == MappedInputManager::SwipeDir::Right) {
    const int prev = (static_cast<int>(activeTab) + 2) % 3;
    switchTab(static_cast<Tab>(prev));
    return;
  }

  // Button navigation: Left/Right switches tabs
  if (mappedInput.wasReleased(MappedInputManager::Button::Left)) {
    const int prev = (static_cast<int>(activeTab) + 2) % 3;
    switchTab(static_cast<Tab>(prev));
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    const int next = (static_cast<int>(activeTab) + 1) % 3;
    switchTab(static_cast<Tab>(next));
    return;
  }

  // Confirm toggles sub-mode on Hours / History
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (activeTab == Tab::Hours) {
      hoursLast7d = !hoursLast7d;
      requestUpdate();
      return;
    }
    if (activeTab == Tab::History) {
      historyBooks = !historyBooks;
      scrollOffset = 0;
      requestUpdate();
      return;
    }
  }

  // Scrolling on History tab (or switching tabs via Up/Down on Overview/Hours)
  const bool stepDown =
      mappedInput.wasReleased(MappedInputManager::Button::Down) || swipe == MappedInputManager::SwipeDir::Up;
  const bool stepUp =
      mappedInput.wasReleased(MappedInputManager::Button::Up) || swipe == MappedInputManager::SwipeDir::Down;

  if (activeTab == Tab::History) {
    const int totalItems = static_cast<int>(historyBooks ? books.size() : daysDesc.size());
    const int maxOffset = std::max(0, totalItems - visibleRows);
    const int pageStep = std::max(1, visibleRows - 1);
    if (stepDown && scrollOffset < maxOffset) {
      scrollOffset = std::min(maxOffset, scrollOffset + pageStep);
      requestUpdate();
    } else if (stepUp && scrollOffset > 0) {
      scrollOffset = std::max(0, scrollOffset - pageStep);
      requestUpdate();
    }
  } else {
    if (stepDown) {
      switchTab(static_cast<Tab>((static_cast<int>(activeTab) + 1) % 3));
    } else if (stepUp) {
      switchTab(static_cast<Tab>((static_cast<int>(activeTab) + 2) % 3));
    }
  }
}

void ReadingStatsActivity::drawKpiCard(const Rect& r, const char* label, const char* value, const char* sub) const {
  renderer.drawRoundedRect(r.x, r.y, r.width, r.height, 2, 10, true);

  const int padX = 12;
  const int labelY = r.y + 10;
  const int valueY = r.y + 34;
  const int subY = r.y + r.height - renderer.getLineHeight(SMALL_FONT_ID) - 8;

  const auto truncLabel = renderer.truncatedText(SMALL_FONT_ID, label, r.width - 2 * padX);
  renderer.drawText(SMALL_FONT_ID, r.x + padX, labelY, truncLabel.c_str(), true);

  const auto truncVal = renderer.truncatedText(UI_12_FONT_ID, value, r.width - 2 * padX, EpdFontFamily::BOLD);
  renderer.drawText(UI_12_FONT_ID, r.x + padX, valueY, truncVal.c_str(), true, EpdFontFamily::BOLD);

  if (sub && sub[0] != '\0') {
    const auto truncSub = renderer.truncatedText(SMALL_FONT_ID, sub, r.width - 2 * padX);
    renderer.drawText(SMALL_FONT_ID, r.x + padX, subY, truncSub.c_str(), true);
  }
}

void ReadingStatsActivity::drawSubToggle(const Rect& r, const char* leftLabel, const char* rightLabel,
                                         const bool rightSelected) {
  hasSubToggle = true;
  const int halfW = (r.width - 6) / 2;
  subToggleRects[0] = Rect{r.x, r.y, halfW, r.height};
  subToggleRects[1] = Rect{r.x + halfW + 6, r.y, r.width - halfW - 6, r.height};

  for (int i = 0; i < 2; ++i) {
    const bool sel = (i == 1) == rightSelected;
    const Rect& sr = subToggleRects[i];
    if (sel) {
      renderer.fillRoundedRect(sr.x, sr.y, sr.width, sr.height, 8, Color::Black);
    } else {
      renderer.drawRoundedRect(sr.x, sr.y, sr.width, sr.height, 1, 8, true);
    }
    const char* txt = i == 0 ? leftLabel : rightLabel;
    const auto style = sel ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
    const int tw = renderer.getTextWidth(SMALL_FONT_ID, txt, style);
    const int th = renderer.getLineHeight(SMALL_FONT_ID);
    renderer.drawText(SMALL_FONT_ID, sr.x + (sr.width - tw) / 2, sr.y + (sr.height - th) / 2, txt, !sel, style);
  }
}

void ReadingStatsActivity::renderOverview(const Rect& body) {
  hasSubToggle = false;
  int y = body.y;
  const int w = body.width;
  const int gap = 10;

  // 1. 2x2 KPI Grid
  const int cardW = (w - gap) / 2;
  const int cardH = 92;

  char valBuf[32];
  char subBuf[48];
  char durBuf[24];

  // Today
  snprintf(valBuf, sizeof(valBuf), "%u %s", static_cast<unsigned>(summary.todayPages), tr(STR_STATS_PAGES_SHORT));
  formatDuration(summary.todaySecs, durBuf, sizeof(durBuf));
  drawKpiCard(Rect{body.x, y, cardW, cardH}, tr(STR_STATS_TODAY), valBuf, durBuf);

  // Streak
  snprintf(valBuf, sizeof(valBuf), "%u %s", static_cast<unsigned>(summary.currentStreak), tr(STR_STATS_DAYS_SHORT));
  snprintf(subBuf, sizeof(subBuf), "%s: %u", tr(STR_STATS_BEST), static_cast<unsigned>(summary.bestStreak));
  drawKpiCard(Rect{body.x + cardW + gap, y, w - cardW - gap, cardH}, tr(STR_STATS_STREAK), valBuf, subBuf);

  y += cardH + gap;

  // Daily average
  snprintf(valBuf, sizeof(valBuf), "%.1f %s", static_cast<double>(summary.avgActiveDayPages), tr(STR_STATS_PAGES_SHORT));
  snprintf(subBuf, sizeof(subBuf), "%s: %.1f", tr(STR_STATS_LAST_7D_SHORT), static_cast<double>(summary.avg7dPages));
  drawKpiCard(Rect{body.x, y, cardW, cardH}, tr(STR_STATS_DAILY_AVG), valBuf, subBuf);

  // Total
  snprintf(valBuf, sizeof(valBuf), "%lu %s", static_cast<unsigned long>(summary.totalPages), tr(STR_STATS_PAGES_SHORT));
  formatDuration(summary.totalSecs, durBuf, sizeof(durBuf));
  snprintf(subBuf, sizeof(subBuf), "%s | %u %s", durBuf, static_cast<unsigned>(summary.activeDays),
           tr(STR_STATS_DAYS_SHORT));
  drawKpiCard(Rect{body.x + cardW + gap, y, w - cardW - gap, cardH}, tr(STR_STATS_TOTAL), valBuf, subBuf);

  y += cardH + 14;

  // 2. Last 7 Days Bar Chart Card
  const int insightsH = 82;
  const int chartH = std::max(170, (body.y + body.height) - y - insightsH - 12);
  const Rect chartBox{body.x, y, w, chartH};
  renderer.drawRoundedRect(chartBox.x, chartBox.y, chartBox.width, chartBox.height, 2, 10, true);

  uint16_t maxPages = 1;
  for (int i = 0; i < 7; ++i) {
    if (summary.last7Days[i].pages > maxPages) maxPages = summary.last7Days[i].pages;
  }

  renderer.drawText(UI_10_FONT_ID, chartBox.x + 14, chartBox.y + 10, tr(STR_STATS_LAST_7D_CHART), true,
                    EpdFontFamily::BOLD);
  char maxBuf[24];
  snprintf(maxBuf, sizeof(maxBuf), "max: %u", static_cast<unsigned>(summary.totalPages > 0 ? maxPages : 0));
  const int maxW = renderer.getTextWidth(SMALL_FONT_ID, maxBuf);
  renderer.drawText(SMALL_FONT_ID, chartBox.x + chartBox.width - 14 - maxW, chartBox.y + 13, maxBuf, true);

  const int smallH = renderer.getLineHeight(SMALL_FONT_ID);
  const int plotLeft = chartBox.x + 14;
  const int plotRight = chartBox.x + chartBox.width - 14;
  const int plotW = plotRight - plotLeft;
  const int plotTop = chartBox.y + 42 + smallH;
  const int plotBottom = chartBox.y + chartBox.height - (2 * smallH + 12);
  const int plotH = std::max(40, plotBottom - plotTop);

  // Midline (subtle dashed) & baseline
  const int midY = plotTop + plotH / 2;
  for (int dx = plotLeft; dx < plotRight; dx += 8) {
    renderer.drawLine(dx, midY, std::min(dx + 3, plotRight), midY, true);
  }
  renderer.drawLine(plotLeft, plotBottom, plotRight, plotBottom, 2, true);

  const int colW = plotW / 7;
  const int barW = std::clamp(colW - 16, 16, 42);
  for (int i = 0; i < 7; ++i) {
    const auto& d = summary.last7Days[i];
    const int cx = plotLeft + i * colW + colW / 2;
    const int bx = cx - barW / 2;

    if (d.pages > 0) {
      const int bh = std::max(4, static_cast<int>((static_cast<uint32_t>(d.pages) * plotH) / maxPages));
      renderer.fillRoundedRect(bx, plotBottom - bh, barW, bh, 4, Color::Black);
      char pBuf[12];
      snprintf(pBuf, sizeof(pBuf), "%u", static_cast<unsigned>(d.pages));
      const int pw = renderer.getTextWidth(SMALL_FONT_ID, pBuf);
      renderer.drawText(SMALL_FONT_ID, cx - pw / 2, plotBottom - bh - smallH - 2, pBuf, true);
    } else {
      renderer.fillRect(bx, plotBottom - 2, barW, 2, true);
    }

    // Weekday + DD.MM below baseline
    const char* wd = d.yyyymmdd > 0 ? weekdayLabel(ReadingStatsStore::weekdayMonday0(d.yyyymmdd)) : "-";
    const auto wdStyle = (i == 6) ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
    const int wdw = renderer.getTextWidth(SMALL_FONT_ID, wd, wdStyle);
    renderer.drawText(SMALL_FONT_ID, cx - wdw / 2, plotBottom + 5, wd, true, wdStyle);

    if (d.yyyymmdd > 0) {
      char dmBuf[12];
      snprintf(dmBuf, sizeof(dmBuf), "%02u.%02u", static_cast<unsigned>(d.yyyymmdd % 100),
               static_cast<unsigned>((d.yyyymmdd / 100) % 100));
      const int dmw = renderer.getTextWidth(SMALL_FONT_ID, dmBuf);
      renderer.drawText(SMALL_FONT_ID, cx - dmw / 2, plotBottom + 5 + smallH, dmBuf, true);
    }
  }

  y += chartH + 12;

  // 3. Insights card (Peak hour + Reading speed)
  const Rect infoBox{body.x, y, w, std::min(insightsH, body.y + body.height - y)};
  renderer.drawRoundedRect(infoBox.x, infoBox.y, infoBox.width, infoBox.height, 2, 10, true);

  const int row1Y = infoBox.y + 14;
  const int row2Y = infoBox.y + 44;

  // Row 1: Peak hour
  renderer.drawText(SMALL_FONT_ID, infoBox.x + 14, row1Y, tr(STR_STATS_PEAK_HOUR), true);
  char peakBuf[48];
  if (summary.peakHour < 24 && summary.peakHourPages > 0) {
    snprintf(peakBuf, sizeof(peakBuf), "%02u:00-%02u:00 (%lu %s)", static_cast<unsigned>(summary.peakHour),
             static_cast<unsigned>((summary.peakHour + 1) % 24), static_cast<unsigned long>(summary.peakHourPages),
             tr(STR_STATS_PAGES_SHORT));
  } else {
    snprintf(peakBuf, sizeof(peakBuf), "-");
  }
  const int peakW = renderer.getTextWidth(SMALL_FONT_ID, peakBuf, EpdFontFamily::BOLD);
  renderer.drawText(SMALL_FONT_ID, infoBox.x + infoBox.width - 14 - peakW, row1Y, peakBuf, true, EpdFontFamily::BOLD);

  // Row 2: Reading speed
  renderer.drawText(SMALL_FONT_ID, infoBox.x + 14, row2Y, tr(STR_STATS_PACE), true);
  char paceBuf[48];
  if (summary.pagesPerHour > 0.1f) {
    const float minsPerPage = 60.0f / summary.pagesPerHour;
    snprintf(paceBuf, sizeof(paceBuf), "%.0f %s/h (%.1f min)", static_cast<double>(summary.pagesPerHour),
             tr(STR_STATS_PAGES_SHORT), static_cast<double>(minsPerPage));
  } else {
    snprintf(paceBuf, sizeof(paceBuf), "-");
  }
  const int paceW = renderer.getTextWidth(SMALL_FONT_ID, paceBuf, EpdFontFamily::BOLD);
  renderer.drawText(SMALL_FONT_ID, infoBox.x + infoBox.width - 14 - paceW, row2Y, paceBuf, true, EpdFontFamily::BOLD);
}

void ReadingStatsActivity::renderHours(const Rect& body) {
  int y = body.y;
  const int w = body.width;

  // Mode toggle: All time vs Last 7 days
  const int toggleH = 34;
  drawSubToggle(Rect{body.x, y, w, toggleH}, tr(STR_STATS_ALL_TIME), tr(STR_STATS_LAST_7D_SHORT), hoursLast7d);
  y += toggleH + 12;

  const uint32_t* hours = hoursLast7d ? summary.hourTotals7d : summary.hourTotals;
  uint32_t maxH = 1;
  uint32_t sumAll = 0;
  uint8_t peakH = 255;
  uint32_t peakVal = 0;
  for (int h = 0; h < 24; ++h) {
    sumAll += hours[h];
    if (hours[h] > maxH) maxH = hours[h];
    if (hours[h] > peakVal) {
      peakVal = hours[h];
      peakH = static_cast<uint8_t>(h);
    }
  }

  // 24-hour Bar Chart Card
  const int breakdownH = 216;
  const int chartH = std::max(180, (body.y + body.height) - y - breakdownH - 12);
  const Rect chartBox{body.x, y, w, chartH};
  renderer.drawRoundedRect(chartBox.x, chartBox.y, chartBox.width, chartBox.height, 2, 10, true);

  renderer.drawText(UI_10_FONT_ID, chartBox.x + 14, chartBox.y + 10, tr(STR_STATS_BY_HOUR), true, EpdFontFamily::BOLD);
  char peakRight[32];
  if (peakH < 24 && peakVal > 0) {
    snprintf(peakRight, sizeof(peakRight), "%s: %02u:00", tr(STR_STATS_PEAK_SHORT), static_cast<unsigned>(peakH));
  } else {
    snprintf(peakRight, sizeof(peakRight), "0 %s", tr(STR_STATS_PAGES_SHORT));
  }
  const int prW = renderer.getTextWidth(SMALL_FONT_ID, peakRight);
  renderer.drawText(SMALL_FONT_ID, chartBox.x + chartBox.width - 14 - prW, chartBox.y + 13, peakRight, true);

  const int smallH = renderer.getLineHeight(SMALL_FONT_ID);
  const int plotLeft = chartBox.x + 12;
  const int plotRight = chartBox.x + chartBox.width - 12;
  const int plotW = plotRight - plotLeft;
  const int plotTop = chartBox.y + 42 + smallH;
  const int plotBottom = chartBox.y + chartBox.height - (smallH + 14);
  const int plotH = std::max(40, plotBottom - plotTop);

  const int midY = plotTop + plotH / 2;
  for (int dx = plotLeft; dx < plotRight; dx += 8) {
    renderer.drawLine(dx, midY, std::min(dx + 3, plotRight), midY, true);
  }
  renderer.drawLine(plotLeft, plotBottom, plotRight, plotBottom, 2, true);

  const int slotW = plotW / 24;
  const int barW = std::max(4, slotW - 3);
  const int leftPad = (plotW - slotW * 24) / 2;

  for (int h = 0; h < 24; ++h) {
    const int bx = plotLeft + leftPad + h * slotW + (slotW - barW) / 2;
    if (hours[h] > 0) {
      const int bh = std::max(4, static_cast<int>((hours[h] * plotH) / maxH));
      renderer.fillRect(bx, plotBottom - bh, barW, bh, true);
      if (h == peakH) {
        char pvBuf[12];
        snprintf(pvBuf, sizeof(pvBuf), "%lu", static_cast<unsigned long>(hours[h]));
        const int pvw = renderer.getTextWidth(SMALL_FONT_ID, pvBuf);
        const int lx = std::clamp(bx + barW / 2 - pvw / 2, plotLeft, plotRight - pvw);
        renderer.drawText(SMALL_FONT_ID, lx, plotBottom - bh - smallH - 2, pvBuf, true, EpdFontFamily::BOLD);
      }
    } else {
      renderer.fillRect(bx, plotBottom - 2, barW, 2, true);
    }

    if (h % 3 == 0 || h == 23) {
      char hBuf[6];
      snprintf(hBuf, sizeof(hBuf), "%02d", h);
      const int hw = renderer.getTextWidth(SMALL_FONT_ID, hBuf);
      const int lx = std::clamp(bx + barW / 2 - hw / 2, plotLeft, plotRight - hw);
      renderer.drawText(SMALL_FONT_ID, lx, plotBottom + 5, hBuf, true);
    }
  }

  y += chartH + 12;

  // Time-of-day 4-band breakdown card
  const Rect bandBox{body.x, y, w, std::min(breakdownH, body.y + body.height - y)};
  renderer.drawRoundedRect(bandBox.x, bandBox.y, bandBox.width, bandBox.height, 2, 10, true);
  renderer.drawText(UI_10_FONT_ID, bandBox.x + 14, bandBox.y + 10, tr(STR_STATS_TIME_OF_DAY), true,
                    EpdFontFamily::BOLD);

  uint32_t bands[4] = {};
  for (int h = 6; h <= 11; ++h) bands[0] += hours[h];
  for (int h = 12; h <= 17; ++h) bands[1] += hours[h];
  for (int h = 18; h <= 21; ++h) bands[2] += hours[h];
  for (int h = 22; h <= 23; ++h) bands[3] += hours[h];
  for (int h = 0; h <= 5; ++h) bands[3] += hours[h];

  const StrId bandLabels[4] = {StrId::STR_STATS_MORNING, StrId::STR_STATS_AFTERNOON, StrId::STR_STATS_EVENING,
                               StrId::STR_STATS_NIGHT};
  int rowY = bandBox.y + 42;
  const int rowStep = 41;
  const int barLeft = bandBox.x + 14;
  const int barTotalW = bandBox.width - 28;

  for (int i = 0; i < 4; ++i) {
    const int pct = sumAll > 0 ? static_cast<int>((bands[i] * 100 + sumAll / 2) / sumAll) : 0;
    renderer.drawText(SMALL_FONT_ID, barLeft, rowY, I18n::getInstance().get(bandLabels[i]), true);

    char statBuf[32];
    snprintf(statBuf, sizeof(statBuf), "%lu %s (%d%%)", static_cast<unsigned long>(bands[i]), tr(STR_STATS_PAGES_SHORT),
             pct);
    const int sw = renderer.getTextWidth(SMALL_FONT_ID, statBuf, EpdFontFamily::BOLD);
    renderer.drawText(SMALL_FONT_ID, bandBox.x + bandBox.width - 14 - sw, rowY, statBuf, true, EpdFontFamily::BOLD);

    const int trackY = rowY + smallH + 4;
    renderer.fillRectDither(barLeft, trackY, barTotalW, 8, Color::LightGray);
    if (sumAll > 0 && bands[i] > 0) {
      const int fillW = std::max(4, static_cast<int>((bands[i] * barTotalW) / sumAll));
      renderer.fillRect(barLeft, trackY, fillW, 8, true);
    }
    rowY += rowStep;
  }
}

void ReadingStatsActivity::renderHistory(const Rect& body) {
  int y = body.y;
  const int w = body.width;

  const int toggleH = 34;
  drawSubToggle(Rect{body.x, y, w, toggleH}, tr(STR_STATS_DAYS_TAB), tr(STR_STATS_BOOKS_TAB), historyBooks);
  y += toggleH + 12;

  const int listH = (body.y + body.height) - y;
  const int rowH = 62;
  visibleRows = std::max(1, listH / rowH);
  const int smallH = renderer.getLineHeight(SMALL_FONT_ID);

  const int totalItems = static_cast<int>(historyBooks ? books.size() : daysDesc.size());
  if (totalItems == 0) {
    UITheme::drawCenteredWrappedText(renderer, Rect{body.x + 16, y + 40, w - 32, 120}, UI_10_FONT_ID,
                                     tr(STR_STATS_EMPTY), 3, true);
    return;
  }

  const int maxOffset = std::max(0, totalItems - visibleRows);
  scrollOffset = std::clamp(scrollOffset, 0, maxOffset);

  if (!historyBooks) {
    uint16_t maxPages = 1;
    for (const auto& d : daysDesc) {
      if (d.pages > maxPages) maxPages = d.pages;
    }

    for (int i = 0; i < visibleRows && scrollOffset + i < totalItems; ++i) {
      const auto& d = daysDesc[scrollOffset + i];
      const int ry = y + i * rowH;

      char dateBuf[32];
      snprintf(dateBuf, sizeof(dateBuf), "%02u.%02u.%04u (%s)", static_cast<unsigned>(d.yyyymmdd % 100),
               static_cast<unsigned>((d.yyyymmdd / 100) % 100), static_cast<unsigned>(d.yyyymmdd / 10000),
               weekdayLabel(ReadingStatsStore::weekdayMonday0(d.yyyymmdd)));
      renderer.drawText(UI_10_FONT_ID, body.x + 4, ry + 4, dateBuf, true, EpdFontFamily::BOLD);

      char durBuf[24];
      formatDuration(d.secs, durBuf, sizeof(durBuf));
      const uint8_t ph = peakHourForDay(d);
      char rightBuf[48];
      if (ph < 24) {
        snprintf(rightBuf, sizeof(rightBuf), "%u %s | %s | %02uh", static_cast<unsigned>(d.pages),
                 tr(STR_STATS_PAGES_SHORT), durBuf, static_cast<unsigned>(ph));
      } else {
        snprintf(rightBuf, sizeof(rightBuf), "%u %s | %s", static_cast<unsigned>(d.pages), tr(STR_STATS_PAGES_SHORT),
                 durBuf);
      }
      const int rw = renderer.getTextWidth(SMALL_FONT_ID, rightBuf);
      renderer.drawText(SMALL_FONT_ID, body.x + w - 4 - rw, ry + 7, rightBuf, true);

      const int barY = ry + 34;
      renderer.fillRectDither(body.x + 4, barY, w - 8, 7, Color::LightGray);
      if (d.pages > 0) {
        const int fillW = std::max(4, static_cast<int>((static_cast<uint32_t>(d.pages) * (w - 8)) / maxPages));
        renderer.fillRect(body.x + 4, barY, fillW, 7, true);
      }
      renderer.drawLine(body.x, ry + rowH - 2, body.x + w, ry + rowH - 2, true);
    }
  } else {
    uint32_t maxBookPages = 1;
    for (const auto& b : books) {
      if (b.pages > maxBookPages) maxBookPages = b.pages;
    }

    for (int i = 0; i < visibleRows && scrollOffset + i < totalItems; ++i) {
      const auto& b = books[scrollOffset + i];
      const int ry = y + i * rowH;

      const auto truncTitle = renderer.truncatedText(UI_10_FONT_ID, b.title.c_str(), w - 8, EpdFontFamily::BOLD);
      renderer.drawText(UI_10_FONT_ID, body.x + 4, ry + 2, truncTitle.c_str(), true, EpdFontFamily::BOLD);

      char durBuf[24];
      formatDuration(b.secs, durBuf, sizeof(durBuf));
      char metaBuf[48];
      snprintf(metaBuf, sizeof(metaBuf), "%lu %s | %s", static_cast<unsigned long>(b.pages), tr(STR_STATS_PAGES_SHORT),
               durBuf);
      renderer.drawText(SMALL_FONT_ID, body.x + 4, ry + 26, metaBuf, true);

      if (b.lastDate > 0) {
        char lastBuf[20];
        snprintf(lastBuf, sizeof(lastBuf), "%02u.%02u.%04u", static_cast<unsigned>(b.lastDate % 100),
                 static_cast<unsigned>((b.lastDate / 100) % 100), static_cast<unsigned>(b.lastDate / 10000));
        const int lw = renderer.getTextWidth(SMALL_FONT_ID, lastBuf);
        renderer.drawText(SMALL_FONT_ID, body.x + w - 4 - lw, ry + 26, lastBuf, true);
      }

      const int barY = ry + 26 + smallH + 4;
      renderer.fillRectDither(body.x + 4, barY, w - 8, 6, Color::LightGray);
      if (b.pages > 0) {
        const int fillW = std::max(4, static_cast<int>((b.pages * (w - 8)) / maxBookPages));
        renderer.fillRect(body.x + 4, barY, fillW, 6, true);
      }
      renderer.drawLine(body.x, ry + rowH - 2, body.x + w, ry + rowH - 2, true);
    }
  }

  // Page / scroll indicator if more items exist
  if (totalItems > visibleRows) {
    char pgBuf[24];
    const int shownEnd = std::min(totalItems, scrollOffset + visibleRows);
    snprintf(pgBuf, sizeof(pgBuf), "%d-%d / %d", scrollOffset + 1, shownEnd, totalItems);
    const int pw = renderer.getTextWidth(SMALL_FONT_ID, pgBuf);
    renderer.drawText(SMALL_FONT_ID, body.x + (w - pw) / 2, body.y + body.height - smallH, pgBuf, true);
  }
}

void ReadingStatsActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getInstance().getContentArea(renderer);
  const Rect headerRect = UITheme::getInstance().getHeaderRect(renderer, true, false);
  GUI.drawHeader(renderer, headerRect, tr(STR_STATS_TITLE), nullptr, true);

  const int sidePad = std::max(14, metrics.contentSidePadding);
  const int bodyX = content.x + sidePad;
  const int bodyW = content.width - 2 * sidePad;

  // 3-Tab bar right under header
  const int tabY = headerRect.y + headerRect.height + 6;
  const int tabH = 40;
  const int tabGap = 6;
  const int tabW = (bodyW - 2 * tabGap) / 3;
  const StrId tabLabels[3] = {StrId::STR_STATS_TAB_OVERVIEW, StrId::STR_STATS_TAB_HOURS, StrId::STR_STATS_TAB_HISTORY};

  for (int i = 0; i < 3; ++i) {
    const bool active = static_cast<int>(activeTab) == i;
    const int tx = bodyX + i * (tabW + tabGap);
    const int tw = (i == 2) ? (bodyX + bodyW - tx) : tabW;
    tabRects[i] = Rect{tx, tabY, tw, tabH};

    if (active) {
      renderer.fillRoundedRect(tx, tabY, tw, tabH, 10, Color::Black);
    } else {
      renderer.drawRoundedRect(tx, tabY, tw, tabH, 2, 10, true);
    }
    const auto style = active ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
    const auto txt = renderer.truncatedText(UI_10_FONT_ID, I18n::getInstance().get(tabLabels[i]), tw - 10, style);
    const int textW = renderer.getTextWidth(UI_10_FONT_ID, txt.c_str(), style);
    const int textH = renderer.getLineHeight(UI_10_FONT_ID);
    renderer.drawText(UI_10_FONT_ID, tx + (tw - textW) / 2, tabY + (tabH - textH) / 2, txt.c_str(), !active, style);
  }

  int bodyY = tabY + tabH + 12;
  const int bottomLimit = content.y + content.height - metrics.buttonHintsHeight - 8;

  // Unsynced clock notice if RTC has no valid date yet
  if (summary.todayDate == 0) {
    const int warnH = 34;
    renderer.drawRoundedRect(bodyX, bodyY, bodyW, warnH, 1, 6, true);
    const auto warnTxt = renderer.truncatedText(SMALL_FONT_ID, tr(STR_STATS_SYNC_CLOCK_HINT), bodyW - 16);
    const int ww = renderer.getTextWidth(SMALL_FONT_ID, warnTxt.c_str());
    const int wh = renderer.getLineHeight(SMALL_FONT_ID);
    renderer.drawText(SMALL_FONT_ID, bodyX + (bodyW - ww) / 2, bodyY + (warnH - wh) / 2, warnTxt.c_str(), true);
    bodyY += warnH + 10;
  }

  const Rect bodyRect{bodyX, bodyY, bodyW, std::max(100, bottomLimit - bodyY)};
  switch (activeTab) {
    case Tab::Overview:
      renderOverview(bodyRect);
      break;
    case Tab::Hours:
      renderHours(bodyRect);
      break;
    case Tab::History:
      renderHistory(bodyRect);
      break;
  }

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), activeTab == Tab::Overview ? "" : tr(STR_SELECT),
                                            tr(STR_DIR_LEFT), tr(STR_DIR_RIGHT));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  renderer.displayBuffer();
}
