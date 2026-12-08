#pragma once

#include <cstddef>
#include <cstdint>

// Fixed-scalar active-reading summary. The owner reports turn outcomes before
// render and completed pages after render; no allocation or I/O occurs here.
class ReaderSession {
 public:
  struct HourBucket {
    uint32_t yyyymmdd = 0;  // Local date, e.g. 20261208
    uint8_t hour = 0;       // Local hour 0..23
    uint16_t pages = 0;
    uint32_t secs = 0;
  };

  static constexpr size_t MAX_BUCKETS = 16;

  void noteTurn(bool forward, bool succeeded);
  void onRenderComplete(uint32_t monotonicMs, int64_t trustedEpoch, int progressBp);
  // Capture final page dwell before closing the book or sleeping (counts 1 page if >= 15s on it).
  void finish(uint32_t monotonicMs, int64_t trustedEpoch);
  void reset();

  bool isEmitWorthy() const { return startEpoch > 0 && duration >= 10 && endTime() > startEpoch; }
  int64_t startTime() const { return startEpoch; }
  int64_t endTime() const { return startEpoch > 0 ? startEpoch + duration : 0; }
  uint32_t durationSeconds() const { return duration; }
  uint16_t startProgressBp() const { return startProgress; }
  uint16_t endProgressBp() const { return endProgress; }

  uint16_t pagesRead() const { return totalPages; }
  const HourBucket* hourBuckets() const { return buckets; }
  size_t hourBucketCount() const { return bucketCount; }
  bool hasPendingStats() const { return bucketCount > 0; }
  bool shouldCheckpoint() const { return pendingPages >= 20 || bucketCount >= MAX_BUCKETS - 1; }
  void clearPendingStats() {
    bucketCount = 0;
    pendingPages = 0;
  }

 private:
  static uint16_t clampProgress(int progressBp);
  void addPageToBucket(int64_t epoch, uint32_t pageSecs);

  uint32_t anchorMs = 0;
  int64_t anchorEpoch = 0;
  int64_t startEpoch = 0;
  uint32_t duration = 0;
  uint16_t anchorProgress = 0;
  uint16_t startProgress = 0;
  uint16_t endProgress = 0;
  uint16_t totalPages = 0;
  uint16_t pendingPages = 0;
  HourBucket buckets[MAX_BUCKETS] = {};
  uint8_t bucketCount = 0;
  bool hasAnchor = false;
  bool pendingForward = false;
};
