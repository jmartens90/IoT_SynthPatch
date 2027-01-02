// rxhealth.h - does every audio sample that the ADC makes really arrive? (v3.72.3)
//
// The frequency is measured by counting samples: 48000 of them are one second. If a block of 256 gets lost on
// the way, the wave makes a jump and the "second" is too long, for both oscillators at the same time. So this
// keeps the books of the capture task (freq.cpp). There are three places where it can go wrong, and every one
// has its own number:
//   made   blocks that the DMA reported, per second   below 48000 = its interrupt came too late. Two full blocks then
//          give one report and the first is gone, WITHOUT an overflow event. That happens when something blocks
//          the interrupts of that core for more than 5 ms (v3.72 did, see ui_task.h)
//   taken  frames that the task really got           below made = the task is too slow, or is kept waiting
//   lost   blocks that the driver threw away (its own overflow event), because nobody fetched them in time
// Plain C++ without Arduino: tested on a PC with tools/test_rxhealth.cpp.
#pragma once
#include <algorithm>
#include <cstdint>

namespace rxhealth {

constexpr int BLOCK = 256;          // frames in one DMA buffer
constexpr double WINDOW_US = 2e6;   // the rates are of the last 2 seconds
constexpr float LOW_FPS = 47600;    // a window holds 375 blocks, so the rate moves 128 by itself: 2 or 3 blocks less

struct Report {
  float takenFps = 0, madeFps = 0;            // of the last window
  float takenLow = 0;                         // the worst window since the start
  uint32_t lost = 0, lostNow = 0;             // blocks that the driver threw away: since the start, in the last window
  uint32_t missed = 0;                        // blocks that were never reported, since the start (from the clock: +-1)
  uint32_t firstLostS = 0, lastLostS = 0;     // when (seconds since the start)
  uint32_t windows = 0, badWindows = 0;       // how many windows lost something
  uint32_t fails = 0, partial = 0;            // i2s_read said no / gave less than a whole block
  uint32_t flat = 0;                          // blocks in which both inputs stood completely still: no ADC data
  float gapAvgUs = 0, busyAvgUs = 0;          // of the last window: from read to read, and the work per block
  uint32_t gapMaxUs = 0, busyMaxUs = 0;       // of the last window
  uint32_t gapTopUs = 0, busyTopUs = 0, busyLowUs = 0;  // since the start. Low = the work when nobody disturbs it
  // Of the time that it has for a block (5333 us), how much does it need? Above 100 % it can't keep up
  float needPercent() const { return busyAvgUs / (BLOCK / 48000.0f * 1e6f) * 100; }
};

class Watch {
 public:
  // After every read. atUs = the time now, made / lost = new events of the driver since the last call
  void block(int64_t atUs, int frames, bool failed, bool flat, int made, int lost) {
    if (!beganUs_) {  // the first read: from here on it counts
      beganUs_ = startUs_ = lastUs_ = atUs;
      return;
    }
    const uint32_t gap = (uint32_t)(atUs - lastUs_);
    lastUs_ = atUs;
    frames_ += frames, made_ += made, lost_ += lost, n_++, allMade_ += made;
    gapSum_ += gap, gapMax_ = std::max(gapMax_, gap);
    r_.fails += failed, r_.partial += !failed && frames < BLOCK, r_.flat += flat;
    r_.gapTopUs = std::max(r_.gapTopUs, gap);
    if (lost) {
      r_.lastLostS = (uint32_t)((atUs - beganUs_) / 1000000);
      if (!r_.lost) r_.firstLostS = r_.lastLostS;
      r_.lost += lost;
    }
    const double us = (double)(atUs - startUs_);
    if (us < WINDOW_US) return;
    r_.takenFps = (float)(frames_ * 1e6 / us), r_.madeFps = (float)(made_ * (double)BLOCK * 1e6 / us);
    r_.takenLow = r_.windows ? std::min(r_.takenLow, r_.takenFps) : r_.takenFps;
    const double due = (double)(atUs - beganUs_) * 48000 / 1e6 / BLOCK - allMade_;
    r_.missed = due > 2 ? (uint32_t)due : 0;  // (one or two are always on their way)
    r_.windows++, r_.badWindows += lost_ > 0 || r_.madeFps < LOW_FPS, r_.lostNow = lost_;
    r_.gapAvgUs = (float)(gapSum_ / n_), r_.gapMaxUs = gapMax_;
    r_.busyAvgUs = busyN_ ? (float)(busySum_ / busyN_) : 0, r_.busyMaxUs = busyMax_;
    startUs_ = atUs, frames_ = made_ = lost_ = n_ = busyN_ = 0, gapSum_ = busySum_ = 0, gapMax_ = busyMax_ = 0;
  }
  // After the work on that block
  void worked(uint32_t us) {
    busySum_ += us, busyN_++, busyMax_ = std::max(busyMax_, us);
    r_.busyTopUs = std::max(r_.busyTopUs, us);
    r_.busyLowUs = r_.busyLowUs ? std::min(r_.busyLowUs, us) : us;
  }
  const Report &report() const { return r_; }

 private:
  Report r_;
  int64_t beganUs_ = 0, startUs_ = 0, lastUs_ = 0;
  uint32_t frames_ = 0, made_ = 0, lost_ = 0, n_ = 0, busyN_ = 0, gapMax_ = 0, busyMax_ = 0;
  uint64_t allMade_ = 0;
  double gapSum_ = 0, busySum_ = 0;
};

// One sentence: what is the matter?
inline const char *verdict(const Report &r) {
  if (!r.windows) return "Still counting";
  if (r.fails && r.takenFps < 1000) return "No samples from the audio input chip";
  if (r.madeFps < LOW_FPS) return "Samples are being lost: something blocks the interrupts for too long";
  if (r.madeFps > 48400) return "The clock of the audio input chip is too fast";
  if (r.lostNow) return r.needPercent() > 95 ? "Samples are being lost: the work per block takes too long" : "Samples are being lost: the task has to wait too long";
  if (r.flat) return "No block was lost on the way, but the chip sometimes sent nothing";
  if (r.lost || r.badWindows) return "Good now, but samples were lost earlier";
  return "Every sample arrives";
}

}  // namespace rxhealth
