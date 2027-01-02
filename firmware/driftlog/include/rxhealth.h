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
  uint32_t missedNow = 0;                     // as `missed` below, in the last window
  // Blocks of 256 frames (5.33 ms of both inputs) that the DMA filled but never reported, since the start. Found with the
  // clock: the count stays a whole block behind. Not in `lost`: those were reported, and thrown away after that
  uint32_t missed = 0;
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

// One problem, for the log (caplog.h). It is told a moment later, when the task has caught up again
struct Event {
  int64_t atUs = 0;                  // of the first sign
  uint32_t got = 0, due = 0;         // frames that came in around it, and how many it should have been
  uint32_t missed = 0, lost = 0;     // blocks, as in Report
  uint32_t gapUs = 0, busyUs = 0;    // the longest time between two reads, and the longest work
  uint32_t waiting = 0;              // the most reports that waited in the queue of the driver
  bool flat = false;                 // the chip sent nothing
  const char *who = "";              // what the module was writing or reading just then
};

class Watch {
 public:
  static constexpr int LOOK = 24;       // reads that an Event looks back over
  static constexpr int CATCH_UP = 10;   // reads after the last sign, then it is told
  static constexpr uint32_t GAP_US = 38000;  // the buffers hold 43 ms
  // After every read. atUs = the time now, made / lost = new events of the driver since the last call.
  // True = there is a hole in the samples: whoever follows the phase of a wave has to begin again
  bool block(int64_t atUs, int frames, bool failed, bool flat, int made, int lost) {
    if (!beganUs_) {  // the first read: from here on it counts
      beganUs_ = startUs_ = lastUs_ = atUs;
      return false;
    }
    const uint32_t gap = (uint32_t)(atUs - lastUs_);
    lastUs_ = atUs;
    frames_ += frames, made_ += made, lost_ += lost, n_++, allMade_ += made;
    gapSum_ += gap, gapMax_ = std::max(gapMax_, gap);
    r_.fails += failed, r_.partial += !failed && frames < BLOCK, r_.flat += flat;
    r_.gapTopUs = std::max(r_.gapTopUs, gap);
    const int gone = behind(atUs);
    if (gone || lost) {
      r_.lastLostS = (uint32_t)((atUs - beganUs_) / 1000000);
      if (!r_.lost && !r_.missed) r_.firstLostS = r_.lastLostS;
    }
    r_.missed += gone, missed_ += gone, r_.lost += lost;
    const bool hole = gone || lost || gap > GAP_US;
    remember(atUs, frames, gap, made, gone, lost, flat, hole);
    const double us = (double)(atUs - startUs_);
    if (us < WINDOW_US) return hole;
    r_.takenFps = (float)(frames_ * 1e6 / us), r_.madeFps = (float)(made_ * (double)BLOCK * 1e6 / us);
    r_.takenLow = r_.windows ? std::min(r_.takenLow, r_.takenFps) : r_.takenFps;
    r_.windows++, r_.badWindows += lost_ > 0 || missed_ > 0, r_.lostNow = lost_, r_.missedNow = missed_;
    r_.gapAvgUs = (float)(gapSum_ / n_), r_.gapMaxUs = gapMax_;
    r_.busyAvgUs = busyN_ ? (float)(busySum_ / busyN_) : 0, r_.busyMaxUs = busyMax_;
    startUs_ = atUs, frames_ = made_ = missed_ = lost_ = n_ = busyN_ = 0, gapSum_ = busySum_ = 0, gapMax_ = busyMax_ = 0;
    return hole;
  }
  // Something for the log? Ask after every block
  bool event(Event &out) {
    if (!left_ || --left_) return false;
    const Seen &a = seen_[at_ % LOOK];  // the oldest
    const int64_t from = nr_ >= LOOK ? a.atUs : beganUs_;
    const int have = nr_ < LOOK ? nr_ : LOOK - 1;  // (the frames of the oldest came before its time)
    for (int i = 0; i < have; i++) e_.got += seen_[(at_ - 1 - i + 2 * LOOK) % LOOK].frames;
    e_.due = (uint32_t)((lastUs_ - from) * 48000 / 1000000);
    out = e_;
    return true;
  }
  void blame(const char *who) {  // only the first name counts
    if (left_ && !*e_.who && who) e_.who = who;
  }
  // After the work on that block
  void worked(uint32_t us) {
    busySum_ += us, busyN_++, busyMax_ = std::max(busyMax_, us);
    r_.busyTopUs = std::max(r_.busyTopUs, us);
    if (left_) e_.busyUs = std::max(e_.busyUs, us);
    lastBusy_ = us;
    r_.busyLowUs = r_.busyLowUs ? std::min(r_.busyLowUs, us) : us;
  }
  const Report &report() const { return r_; }

 private:
  // How many blocks is the count behind on the clock? Reading late makes it less than one behind, and that is made up at once.
  // A block that was never reported stays away: behind for four reads in a row
  int behind(int64_t atUs) {
    const double lag = (double)(atUs - beganUs_) * 48000 / 1e6 / BLOCK - (double)allMade_;
    if (!haveBase_ || lag < base_) base_ = lag, haveBase_ = true;
    base_ += (lag - base_) * 1e-4;  // (slowly after it: two clocks are never quite the same, and that is no loss)
    if (lag < base_ + 0.6) return over_ = 0;
    least_ = over_ ? std::min(least_, lag) : lag;
    if (++over_ < 4) return 0;
    const int n = std::max(1, (int)(least_ - base_ + 0.5));
    base_ += n, over_ = 0;
    return n;
  }
  struct Seen {
    int64_t atUs;
    int frames;
  };
  void remember(int64_t atUs, int frames, uint32_t gap, int waiting, int gone, int lost, bool flat, bool hole) {
    seen_[at_ % LOOK] = {atUs, frames}, at_ = (at_ + 1) % LOOK, nr_ += nr_ < LOOK;
    if (hole || (flat && !wasFlat_)) {
      if (!left_) e_ = Event(), e_.atUs = atUs, e_.busyUs = lastBusy_;
      left_ = CATCH_UP;
    }
    wasFlat_ = flat;
    if (!left_) return;
    e_.missed += gone, e_.lost += lost, e_.flat |= flat;
    e_.gapUs = std::max(e_.gapUs, gap), e_.waiting = std::max<uint32_t>(e_.waiting, waiting);
  }
  Report r_;
  Event e_;
  Seen seen_[LOOK] = {};
  int at_ = 0, nr_ = 0, left_ = 0, over_ = 0;
  bool haveBase_ = false, wasFlat_ = false;
  double base_ = 0, least_ = 0;
  uint32_t lastBusy_ = 0, missed_ = 0;
  int64_t beganUs_ = 0, startUs_ = 0, lastUs_ = 0;
  uint32_t frames_ = 0, made_ = 0, lost_ = 0, n_ = 0, busyN_ = 0, gapMax_ = 0, busyMax_ = 0;
  uint64_t allMade_ = 0;
  double gapSum_ = 0, busySum_ = 0;
};

// One sentence: what is the matter?
inline const char *verdict(const Report &r) {
  if (!r.windows) return "Still counting";
  if (r.fails && r.takenFps < 1000) return "No samples from the audio input chip";
  if (r.madeFps < LOW_FPS || r.missedNow) return "Samples are being lost: something blocks the interrupts for too long";
  if (r.madeFps > 48400) return "The clock of the audio input chip is too fast";
  if (r.lostNow) return r.needPercent() > 95 ? "Samples are being lost: the work per block takes too long" : "Samples are being lost: the task has to wait too long";
  if (r.lost || r.missed) return "Good now, but samples were lost earlier";
  if (r.flat > 60) return "No block was lost on the way, but the chip sometimes sent nothing";  // (0.2 s after the start is normal)
  return "Every sample arrives";
}

}  // namespace rxhealth
