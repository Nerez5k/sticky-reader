#include "ReadingStatsStore.h"

#include <ArduinoJson.h>
#include <HalClock.h>
#include <HalStorage.h>
#include <Logging.h>
#include <TrustedTime.h>
#include <Utf8.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace {
constexpr char STATS_DIR[] = "/.crosspoint";
constexpr char DAILY_CSV_PATH[] = "/.crosspoint/reading_stats_daily.csv";
constexpr char DAILY_CSV_TMP[] = "/.crosspoint/reading_stats_daily.csv.tmp";
constexpr char BOOKS_CSV_PATH[] = "/.crosspoint/reading_stats_books.csv";
constexpr char BOOKS_CSV_TMP[] = "/.crosspoint/reading_stats_books.csv.tmp";
constexpr char LEGACY_SESSIONS_PATH[] = "/.crosspoint/reading_sessions.jsonl";

constexpr uint32_t MIN_VALID_DATE = 20250101;
constexpr uint32_t MAX_VALID_DATE = 20991231;
constexpr size_t MAX_TITLE_BYTES = 96;

std::string sanitizeTitle(const std::string& raw) {
  std::string out;
  out.reserve(std::min(raw.size(), MAX_TITLE_BYTES));
  for (char c : raw) {
    if (c == '\t' || c == '\r' || c == '\n') {
      out.push_back(' ');
    } else {
      out.push_back(c);
    }
  }
  if (out.size() > MAX_TITLE_BYTES) {
    out.resize(utf8SafeTruncateBuffer(out.data(), static_cast<int>(MAX_TITLE_BYTES)));
  }
  // Trim trailing spaces
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

bool readLineFromFile(HalFile& file, char* buf, size_t bufSize) {
  size_t len = 0;
  char ch = 0;
  bool any = false;
  while (file.read(&ch, 1) == 1) {
    any = true;
    if (ch == '\n') break;
    if (ch == '\r') continue;
    if (len + 1 < bufSize) {
      buf[len++] = ch;
    }
  }
  buf[len] = '\0';
  return any;
}

bool parseDateString(const char* s, uint32_t& outDate) {
  int y = 0, m = 0, d = 0;
  if (sscanf(s, "%4d-%2d-%2d", &y, &m, &d) != 3) return false;
  if (y < 2025 || y > 2099 || m < 1 || m > 12 || d < 1 || d > 31) return false;
  outDate = static_cast<uint32_t>(y * 10000 + m * 100 + d);
  return true;
}

void formatDateString(uint32_t yyyymmdd, char* buf, size_t bufSize) {
  snprintf(buf, bufSize, "%04u-%02u-%02u", static_cast<unsigned>(yyyymmdd / 10000),
           static_cast<unsigned>((yyyymmdd / 100) % 100), static_cast<unsigned>(yyyymmdd % 100));
}

bool atomicReplace(const char* tmpPath, const char* finalPath) {
  if (Storage.exists(finalPath)) {
    Storage.remove(finalPath);
  }
  return Storage.rename(tmpPath, finalPath);
}

bool isActiveDay(const DailyReadingStat& d) { return d.pages > 0 || d.secs >= 60; }

}  // namespace

ReadingStatsStore& ReadingStatsStore::getInstance() {
  static ReadingStatsStore instance;
  return instance;
}

// Howard Hinnant civil-from-days / days-from-civil (1970-01-01 = 0)
int32_t ReadingStatsStore::yyyymmddToEpochDays(uint32_t yyyymmdd) {
  int32_t y = static_cast<int32_t>(yyyymmdd / 10000);
  const unsigned m = (yyyymmdd / 100) % 100;
  const unsigned d = yyyymmdd % 100;
  y -= m <= 2;
  const int32_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int32_t>(doe) - 719468;
}

uint32_t ReadingStatsStore::epochDaysToYyyymmdd(int32_t z) {
  z += 719468;
  const int32_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int32_t y = static_cast<int32_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned d = doy - (153 * mp + 2) / 5 + 1;
  const unsigned m = mp + (mp < 10 ? 3 : -9);
  y += (m <= 2);
  return static_cast<uint32_t>(y * 10000 + static_cast<int32_t>(m) * 100 + static_cast<int32_t>(d));
}

int ReadingStatsStore::weekdayMonday0(uint32_t yyyymmdd) {
  // 1970-01-01 was Thursday (3 in Mon=0..Sun=6)
  const int32_t days = yyyymmddToEpochDays(yyyymmdd);
  int wd = static_cast<int>((days + 3) % 7);
  if (wd < 0) wd += 7;
  return wd;
}

uint32_t ReadingStatsStore::todayLocalYyyymmdd() {
  struct tm local {};
  if (halClock.localTime(local) && local.tm_year + 1900 >= 2025 && local.tm_year + 1900 <= 2099) {
    return static_cast<uint32_t>((local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday);
  }
  const int64_t now = trustedtime::trustedNow();
  if (now <= 0) return 0;
  const time_t t = static_cast<time_t>(now);
  localtime_r(&t, &local);
  if (local.tm_year + 1900 < 2025 || local.tm_year + 1900 > 2099) return 0;
  return static_cast<uint32_t>((local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday);
}

bool ReadingStatsStore::load() {
  days_.clear();
  books_.clear();
  const bool hadDaily = Storage.exists(DAILY_CSV_PATH);
  if (hadDaily) {
    loadDailyCsv();
  }
  if (Storage.exists(BOOKS_CSV_PATH)) {
    loadBooksCsv();
  }
  if (!hadDaily && Storage.exists(LEGACY_SESSIONS_PATH)) {
    backfillFromSessionLog();
    if (!days_.empty()) saveDailyCsv();
    if (!books_.empty()) saveBooksCsv();
  }
  loaded_ = true;
  return true;
}

bool ReadingStatsStore::loadDailyCsv() {
  HalFile file = Storage.open(DAILY_CSV_PATH);
  if (!file) return false;

  char line[256];
  while (readLineFromFile(file, line, sizeof(line))) {
    if (line[0] == '\0' || line[0] == '#') continue;
    char* p = line;
    char* comma = strchr(p, ',');
    if (!comma) continue;
    *comma = '\0';

    DailyReadingStat d;
    if (!parseDateString(p, d.yyyymmdd)) continue;
    p = comma + 1;

    // pages,secs,h0..h23
    char* endPtr = nullptr;
    unsigned long pages = strtoul(p, &endPtr, 10);
    if (!endPtr || *endPtr != ',') continue;
    d.pages = static_cast<uint16_t>(std::min<unsigned long>(pages, 65535));
    p = endPtr + 1;

    unsigned long secs = strtoul(p, &endPtr, 10);
    if (!endPtr) continue;
    d.secs = static_cast<uint32_t>(secs);
    p = (*endPtr == ',') ? (endPtr + 1) : endPtr;

    for (int h = 0; h < 24 && *p != '\0'; ++h) {
      unsigned long hp = strtoul(p, &endPtr, 10);
      d.hours[h] = static_cast<uint16_t>(std::min<unsigned long>(hp, 65535));
      if (!endPtr) break;
      p = (*endPtr == ',') ? (endPtr + 1) : endPtr;
    }

    days_.push_back(d);
  }
  file.close();

  std::sort(days_.begin(), days_.end(),
            [](const DailyReadingStat& a, const DailyReadingStat& b) { return a.yyyymmdd < b.yyyymmdd; });
  return true;
}

bool ReadingStatsStore::loadBooksCsv() {
  HalFile file = Storage.open(BOOKS_CSV_PATH);
  if (!file) return false;

  char line[256];
  while (readLineFromFile(file, line, sizeof(line))) {
    if (line[0] == '\0' || line[0] == '#') continue;
    char* t1 = strchr(line, '\t');
    if (!t1) continue;
    *t1 = '\0';
    char* t2 = strchr(t1 + 1, '\t');
    if (!t2) continue;
    *t2 = '\0';
    char* t3 = strchr(t2 + 1, '\t');
    if (!t3) continue;
    *t3 = '\0';

    BookReadingStat b;
    b.pages = static_cast<uint32_t>(strtoul(line, nullptr, 10));
    b.secs = static_cast<uint32_t>(strtoul(t1 + 1, nullptr, 10));
    parseDateString(t2 + 1, b.lastDate);
    b.title = t3 + 1;
    if (!b.title.empty()) {
      books_.push_back(std::move(b));
    }
  }
  file.close();
  return true;
}

void ReadingStatsStore::backfillFromSessionLog() {
  HalFile file = Storage.open(LEGACY_SESSIONS_PATH);
  if (!file) return;

  char line[520];
  while (readLineFromFile(file, line, sizeof(line))) {
    if (line[0] != '{') continue;
    JsonDocument doc;
    if (deserializeJson(doc, line) != DeserializationError::Ok) continue;

    const int64_t start = doc["start"] | static_cast<int64_t>(0);
    const uint32_t secs = doc["secs"] | static_cast<uint32_t>(0);
    const uint16_t pages = doc["pages"] | static_cast<uint16_t>(0);
    const char* titleRaw = doc["title"] | "";
    if (start < 1735689600LL || secs < 10) continue;

    const time_t t = static_cast<time_t>(start);
    struct tm local {};
    localtime_r(&t, &local);
    const uint32_t date =
        static_cast<uint32_t>((local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday);
    if (date < MIN_VALID_DATE || date > MAX_VALID_DATE) continue;
    const uint8_t hour = static_cast<uint8_t>(std::clamp(local.tm_hour, 0, 23));

    auto it = std::find_if(days_.begin(), days_.end(), [date](const DailyReadingStat& d) { return d.yyyymmdd == date; });
    if (it == days_.end()) {
      DailyReadingStat d;
      d.yyyymmdd = date;
      days_.push_back(d);
      it = days_.end() - 1;
    }
    it->pages = static_cast<uint16_t>(std::min<uint32_t>(65535, it->pages + pages));
    it->secs += secs;
    it->hours[hour] = static_cast<uint16_t>(std::min<uint32_t>(65535, it->hours[hour] + pages));

    std::string cleanTitle = sanitizeTitle(titleRaw);
    if (!cleanTitle.empty()) {
      auto bit = std::find_if(books_.begin(), books_.end(),
                              [&cleanTitle](const BookReadingStat& b) { return b.title == cleanTitle; });
      if (bit == books_.end()) {
        books_.push_back(BookReadingStat{cleanTitle, pages, secs, date});
      } else {
        bit->pages += pages;
        bit->secs += secs;
        if (date > bit->lastDate) bit->lastDate = date;
      }
    }
  }
  file.close();

  std::sort(days_.begin(), days_.end(),
            [](const DailyReadingStat& a, const DailyReadingStat& b) { return a.yyyymmdd < b.yyyymmdd; });
  LOG_INF("STATS", "Backfilled %u days and %u books from legacy session log", static_cast<unsigned>(days_.size()),
          static_cast<unsigned>(books_.size()));
}

bool ReadingStatsStore::recordSession(const ReaderSession::HourBucket* buckets, size_t count,
                                      const std::string& bookTitle) {
  if (!buckets || count == 0) return false;
  if (!loaded_) load();

  uint32_t addedPages = 0;
  uint32_t addedSecs = 0;
  uint32_t latestDate = 0;
  bool changed = false;

  for (size_t i = 0; i < count; ++i) {
    const auto& b = buckets[i];
    if (b.yyyymmdd < MIN_VALID_DATE || b.yyyymmdd > MAX_VALID_DATE || b.hour >= 24) continue;
    if (b.pages == 0 && b.secs == 0) continue;

    auto it = std::find_if(days_.begin(), days_.end(),
                           [&b](const DailyReadingStat& d) { return d.yyyymmdd == b.yyyymmdd; });
    if (it == days_.end()) {
      DailyReadingStat d;
      d.yyyymmdd = b.yyyymmdd;
      days_.push_back(d);
      it = days_.end() - 1;
    }
    it->pages = static_cast<uint16_t>(std::min<uint32_t>(65535, it->pages + b.pages));
    it->secs += b.secs;
    it->hours[b.hour] = static_cast<uint16_t>(std::min<uint32_t>(65535, it->hours[b.hour] + b.pages));

    addedPages += b.pages;
    addedSecs += b.secs;
    if (b.yyyymmdd > latestDate) latestDate = b.yyyymmdd;
    changed = true;
  }

  if (!changed) return false;

  std::sort(days_.begin(), days_.end(),
            [](const DailyReadingStat& a, const DailyReadingStat& b) { return a.yyyymmdd < b.yyyymmdd; });

  const std::string cleanTitle = sanitizeTitle(bookTitle);
  if (!cleanTitle.empty()) {
    auto bit = std::find_if(books_.begin(), books_.end(),
                            [&cleanTitle](const BookReadingStat& b) { return b.title == cleanTitle; });
    if (bit == books_.end()) {
      books_.push_back(BookReadingStat{cleanTitle, addedPages, addedSecs, latestDate});
    } else {
      bit->pages += addedPages;
      bit->secs += addedSecs;
      if (latestDate > bit->lastDate) bit->lastDate = latestDate;
    }
    std::sort(books_.begin(), books_.end(), [](const BookReadingStat& a, const BookReadingStat& b) {
      if (a.lastDate != b.lastDate) return a.lastDate > b.lastDate;
      return a.pages > b.pages;
    });
  }

  const bool okDaily = saveDailyCsv();
  const bool okBooks = cleanTitle.empty() ? true : saveBooksCsv();
  LOG_INF("STATS", "Recorded +%lu pages, +%lu secs (%s)", static_cast<unsigned long>(addedPages),
          static_cast<unsigned long>(addedSecs), cleanTitle.c_str());
  return okDaily && okBooks;
}

bool ReadingStatsStore::saveDailyCsv() const {
  Storage.mkdir(STATS_DIR);
  HalFile file = Storage.open(DAILY_CSV_TMP, O_WRONLY | O_CREAT | O_TRUNC);
  if (!file) {
    LOG_ERR("STATS", "Failed to open daily stats tmp file");
    return false;
  }

  const char* header =
      "# date,pages,secs,h0,h1,h2,h3,h4,h5,h6,h7,h8,h9,h10,h11,h12,h13,h14,h15,h16,h17,h18,h19,h20,h21,h22,h23\n";
  bool ok = file.write(header, strlen(header)) == strlen(header);

  char line[256];
  char dateBuf[16];
  for (const auto& d : days_) {
    if (!ok) break;
    formatDateString(d.yyyymmdd, dateBuf, sizeof(dateBuf));
    int pos = snprintf(line, sizeof(line), "%s,%u,%lu", dateBuf, static_cast<unsigned>(d.pages),
                       static_cast<unsigned long>(d.secs));
    for (int h = 0; h < 24 && pos > 0 && static_cast<size_t>(pos) < sizeof(line) - 8; ++h) {
      pos += snprintf(line + pos, sizeof(line) - pos, ",%u", static_cast<unsigned>(d.hours[h]));
    }
    if (pos > 0 && static_cast<size_t>(pos) < sizeof(line) - 2) {
      line[pos++] = '\n';
      line[pos] = '\0';
      ok = file.write(line, pos) == static_cast<size_t>(pos);
    }
  }
  file.close();
  if (!ok) {
    Storage.remove(DAILY_CSV_TMP);
    return false;
  }
  return atomicReplace(DAILY_CSV_TMP, DAILY_CSV_PATH);
}

bool ReadingStatsStore::saveBooksCsv() const {
  Storage.mkdir(STATS_DIR);
  HalFile file = Storage.open(BOOKS_CSV_TMP, O_WRONLY | O_CREAT | O_TRUNC);
  if (!file) {
    LOG_ERR("STATS", "Failed to open book stats tmp file");
    return false;
  }

  const char* header = "# pages\tsecs\tlast_date\ttitle\n";
  bool ok = file.write(header, strlen(header)) == strlen(header);

  char line[256];
  char dateBuf[16];
  for (const auto& b : books_) {
    if (!ok) break;
    formatDateString(b.lastDate, dateBuf, sizeof(dateBuf));
    const int pos = snprintf(line, sizeof(line), "%lu\t%lu\t%s\t%s\n", static_cast<unsigned long>(b.pages),
                             static_cast<unsigned long>(b.secs), dateBuf, b.title.c_str());
    if (pos > 0) {
      ok = file.write(line, pos) == static_cast<size_t>(pos);
    }
  }
  file.close();
  if (!ok) {
    Storage.remove(BOOKS_CSV_TMP);
    return false;
  }
  return atomicReplace(BOOKS_CSV_TMP, BOOKS_CSV_PATH);
}

ReadingStatsSummary ReadingStatsStore::computeSummary() const {
  ReadingStatsSummary s;
  s.todayDate = todayLocalYyyymmdd();

  // If clock is unavailable, anchor 7-day chart at the latest recorded date (if any)
  uint32_t anchorDate = s.todayDate;
  if (anchorDate == 0 && !days_.empty()) {
    anchorDate = days_.back().yyyymmdd;
  }

  const int32_t anchorEpoch = anchorDate > 0 ? yyyymmddToEpochDays(anchorDate) : 0;
  for (int i = 0; i < 7; ++i) {
    if (anchorDate > 0) {
      s.last7Days[i].yyyymmdd = epochDaysToYyyymmdd(anchorEpoch - (6 - i));
    }
  }

  const uint32_t yesterdayDate = anchorDate > 0 ? epochDaysToYyyymmdd(anchorEpoch - 1) : 0;

  // Aggregates + streaks
  int32_t prevActiveEpoch = -1000000;
  uint16_t runStreak = 0;
  uint32_t pages7d = 0;

  for (const auto& d : days_) {
    s.totalPages += d.pages;
    s.totalSecs += d.secs;
    for (int h = 0; h < 24; ++h) {
      s.hourTotals[h] += d.hours[h];
    }

    if (d.yyyymmdd == s.todayDate && s.todayDate != 0) {
      s.todayPages = d.pages;
      s.todaySecs = d.secs;
    }
    if (d.yyyymmdd == yesterdayDate && yesterdayDate != 0) {
      s.yesterdayPages = d.pages;
    }

    if (anchorDate > 0) {
      const int32_t diff = anchorEpoch - yyyymmddToEpochDays(d.yyyymmdd);
      if (diff >= 0 && diff < 7) {
        s.last7Days[6 - diff] = d;
        pages7d += d.pages;
        for (int h = 0; h < 24; ++h) {
          s.hourTotals7d[h] += d.hours[h];
        }
      }
    }

    if (isActiveDay(d)) {
      s.activeDays++;
      const int32_t ep = yyyymmddToEpochDays(d.yyyymmdd);
      if (ep == prevActiveEpoch + 1) {
        runStreak++;
      } else {
        runStreak = 1;
      }
      prevActiveEpoch = ep;
      if (runStreak > s.bestStreak) s.bestStreak = runStreak;
    }
  }

  // Current streak stays alive if the latest active day is today or yesterday
  if (anchorDate > 0 && prevActiveEpoch >= anchorEpoch - 1) {
    s.currentStreak = runStreak;
  } else {
    s.currentStreak = 0;
  }

  if (s.activeDays > 0) {
    s.avgActiveDayPages = static_cast<float>(s.totalPages) / static_cast<float>(s.activeDays);
  }
  s.avg7dPages = static_cast<float>(pages7d) / 7.0f;
  if (s.totalSecs >= 60 && s.totalPages > 0) {
    s.pagesPerHour = static_cast<float>(s.totalPages) * 3600.0f / static_cast<float>(s.totalSecs);
  }

  for (int h = 0; h < 24; ++h) {
    if (s.hourTotals[h] > s.peakHourPages) {
      s.peakHourPages = s.hourTotals[h];
      s.peakHour = static_cast<uint8_t>(h);
    }
  }

  return s;
}
