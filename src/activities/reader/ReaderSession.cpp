#include "ReaderSession.h"

#include <algorithm>
#include <ctime>

namespace {
constexpr uint32_t MIN_DWELL_SECONDS = 2;
constexpr uint32_t MIN_FINAL_PAGE_DWELL_SECONDS = 15;
constexpr uint32_t MAX_DWELL_SECONDS = 1800;
constexpr uint32_t MAX_PAGE_STAT_SECONDS = 300;  // Cap single-page dwell at 5 min for stats
}  // namespace

uint16_t ReaderSession::clampProgress(const int progressBp) {
  return static_cast<uint16_t>(std::clamp(progressBp, 0, 10000));
}

void ReaderSession::addPageToBucket(const int64_t epoch, const uint32_t pageSecs) {
  if (epoch <= 0) return;
  const time_t t = static_cast<time_t>(epoch);
  struct tm local {};
  localtime_r(&t, &local);
  const int year = local.tm_year + 1900;
  if (year < 2025 || year > 2099) return;

  const uint32_t yyyymmdd = static_cast<uint32_t>(year * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday);
  const uint8_t hour = static_cast<uint8_t>(std::clamp(local.tm_hour, 0, 23));

  for (uint8_t i = 0; i < bucketCount; ++i) {
    if (buckets[i].yyyymmdd == yyyymmdd && buckets[i].hour == hour) {
      if (buckets[i].pages < 65535) buckets[i].pages++;
      buckets[i].secs += pageSecs;
      pendingPages++;
      return;
    }
  }
  if (bucketCount < MAX_BUCKETS) {
    buckets[bucketCount++] = HourBucket{yyyymmdd, hour, 1, pageSecs};
    pendingPages++;
  }
}

void ReaderSession::noteTurn(const bool forward, const bool succeeded) { pendingForward = forward && succeeded; }

void ReaderSession::onRenderComplete(const uint32_t monotonicMs, const int64_t trustedEpoch, const int progressBp) {
  const uint16_t progress = clampProgress(progressBp);
  if (pendingForward && hasAnchor && anchorEpoch > 0) {
    const uint32_t elapsedSeconds = (monotonicMs - anchorMs) / 1000;
    if (elapsedSeconds >= MIN_DWELL_SECONDS) {
      const uint32_t contribution = std::min(elapsedSeconds, MAX_DWELL_SECONDS);
      if (duration == 0) {
        startEpoch = anchorEpoch;
        startProgress = anchorProgress;
        endProgress = anchorProgress;
      }
      duration += contribution;
      endProgress = std::max(endProgress, progress);
      if (totalPages < 65535) totalPages++;

      const uint32_t statSecs = std::min(elapsedSeconds, MAX_PAGE_STAT_SECONDS);
      addPageToBucket(trustedEpoch > 0 ? trustedEpoch : anchorEpoch, statSecs);
    }
  }

  anchorMs = monotonicMs;
  anchorEpoch = trustedEpoch;
  anchorProgress = progress;
  hasAnchor = true;
  pendingForward = false;
}

void ReaderSession::finish(const uint32_t monotonicMs, const int64_t trustedEpoch) {
  if (!hasAnchor || anchorEpoch <= 0) return;
  const uint32_t elapsedSeconds = (monotonicMs - anchorMs) / 1000;
  if (elapsedSeconds >= MIN_FINAL_PAGE_DWELL_SECONDS) {
    const uint32_t statSecs = std::min(elapsedSeconds, MAX_PAGE_STAT_SECONDS);
    if (duration == 0) {
      startEpoch = anchorEpoch;
      startProgress = anchorProgress;
      endProgress = anchorProgress;
    }
    duration += statSecs;
    if (totalPages < 65535) totalPages++;
    addPageToBucket(trustedEpoch > 0 ? trustedEpoch : anchorEpoch, statSecs);
    anchorMs = monotonicMs;
  }
}

void ReaderSession::reset() {
  anchorMs = 0;
  anchorEpoch = 0;
  startEpoch = 0;
  duration = 0;
  anchorProgress = 0;
  startProgress = 0;
  endProgress = 0;
  totalPages = 0;
  pendingPages = 0;
  bucketCount = 0;
  hasAnchor = false;
  pendingForward = false;
}
