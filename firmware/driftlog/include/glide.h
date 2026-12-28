// glide.h - v3.42: the pitch slides to the next note instead of jumping (portamento). Pure C++, tested on
// a PC with tools/test_glide.cpp.
//
// Every tick the voltage goes a fixed part of the way that is left. So it starts fast and lands softly,
// like the capacitor in an analogue synth does it. After `seconds` 95 % of the way is done.
#pragma once
#include <math.h>

class Glide {
 public:
  // target = the volts of the note, jump = go there at once (a new note that is not tied to the last one)
  float tick(float target, bool jump, float dt, float seconds) {
    if (jump || !(seconds > 0) || isnan(v_)) return v_ = target;
    v_ += (target - v_) * (1 - expf(-3 * dt / seconds));  // e^-3 = 5 % left
    if (fabsf(target - v_) < 0.0002f) v_ = target;        // a quarter of a cent: arrived
    return v_;
  }
  bool moving(float target) const { return !isnan(v_) && v_ != target; }
  void reset() { v_ = NAN; }  // the jack played something else: the next note has nothing to slide from

 private:
  float v_ = NAN;
};
