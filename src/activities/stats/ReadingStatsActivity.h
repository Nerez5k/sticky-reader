#pragma once

#include <vector>

#include "ReadingStatsStore.h"
#include "activities/Activity.h"
#include "components/themes/BaseTheme.h"

class ReadingStatsActivity final : public Activity {
  enum class Tab : uint8_t { Overview = 0, Hours = 1, History = 2 };

  ReadingStatsSummary summary;
  std::vector<DailyReadingStat> daysDesc;
  std::vector<BookReadingStat> books;

  Tab activeTab = Tab::Overview;
  bool hoursLast7d = false;
  bool historyBooks = false;
  int scrollOffset = 0;
  int visibleRows = 7;

  Rect tabRects[3] = {};
  Rect subToggleRects[2] = {};
  bool hasSubToggle = false;

  void reloadData();
  void switchTab(Tab next);
  void renderOverview(const Rect& body);
  void renderHours(const Rect& body);
  void renderHistory(const Rect& body);

  void drawKpiCard(const Rect& r, const char* label, const char* value, const char* sub) const;
  void drawSubToggle(const Rect& r, const char* leftLabel, const char* rightLabel, bool rightSelected);
  static void formatDuration(uint32_t secs, char* buf, size_t size);
  static const char* weekdayLabel(int monday0);

 public:
  explicit ReadingStatsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("ReadingStats", renderer, mappedInput) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
};
