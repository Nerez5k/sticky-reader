#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "activities/reader/ReaderSession.h"

struct DailyReadingStat {
  uint32_t yyyymmdd = 0;  // Local date, e.g. 20261208
  uint16_t pages = 0;
  uint32_t secs = 0;
  uint16_t hours[24] = {};  // Pages read in each local hour 0..23
};

struct BookReadingStat {
  std::string title;
  uint32_t pages = 0;
  uint32_t secs = 0;
  uint32_t lastDate = 0;  // yyyymmdd
};

struct ReadingStatsSummary {
  uint32_t todayDate = 0;  // 0 if clock not synced
  uint16_t todayPages = 0;
  uint32_t todaySecs = 0;
  uint16_t yesterdayPages = 0;
  uint32_t totalPages = 0;
  uint32_t totalSecs = 0;
  uint16_t activeDays = 0;
  uint16_t currentStreak = 0;
  uint16_t bestStreak = 0;
  float avgActiveDayPages = 0.0f;
  float avg7dPages = 0.0f;
  float pagesPerHour = 0.0f;
  uint8_t peakHour = 255;  // 0..23, or 255 if no hourly data
  uint32_t peakHourPages = 0;
  uint32_t hourTotals[24] = {};
  uint32_t hourTotals7d[24] = {};
  DailyReadingStat last7Days[7] = {};  // Chronological: [0] = 6 days ago .. [6] = today
};

class ReadingStatsStore {
 public:
  static ReadingStatsStore& getInstance();

  bool load();
  bool recordSession(const ReaderSession::HourBucket* buckets, size_t count, const std::string& bookTitle);

  ReadingStatsSummary computeSummary() const;
  const std::vector<DailyReadingStat>& days() const { return days_; }
  const std::vector<BookReadingStat>& books() const { return books_; }

  static uint32_t todayLocalYyyymmdd();
  static int32_t yyyymmddToEpochDays(uint32_t yyyymmdd);
  static uint32_t epochDaysToYyyymmdd(int32_t epochDays);
  static int weekdayMonday0(uint32_t yyyymmdd);  // 0=Mon .. 6=Sun

 private:
  ReadingStatsStore() = default;
  bool loaded_ = false;
  std::vector<DailyReadingStat> days_;
  std::vector<BookReadingStat> books_;

  bool loadDailyCsv();
  bool loadBooksCsv();
  void backfillFromSessionLog();
  bool saveDailyCsv() const;
  bool saveBooksCsv() const;
};

#define READING_STATS ReadingStatsStore::getInstance()
