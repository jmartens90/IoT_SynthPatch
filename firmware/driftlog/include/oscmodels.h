#pragma once
// The sound of the V/oct oscillators (v3.18): a small "macro oscillator".
//
// Ideas taken from Mutable Instruments Braids (Emilie Gillet, eurorack/braids, MIT license):
//   - one oscillator, many models, and every model has the same two knobs: TIMBRE and COLOR.
//     What they do depends on the model, but turning them always changes the sound smoothly.
//   - the samples are made in blocks in a normal task, not one by one in an interrupt; the
//     interrupt only plays them out of a buffer (braids.cc: audio_samples[kNumBlocks][kBlockSize])
//   - knob values glide from the old to the new value across a block, so turning or modulating
//     a knob never makes a step (braids/parameter_interpolation.h)
//   - sharp edges (saw, square, sync) get a band-limiting correction right at the jump
//     (braids/analog_oscillator: ThisBlepSample/NextBlepSample; here the float "polyBLEP" form)
// The code below is written new for this module (floats, plain C++), not copied.
//
// Pure C++: no Arduino, so it can be tested on a PC (tools/test_oscmodels.cpp).

#include <math.h>
#include <stdint.h>

namespace oscmodels {

constexpr int COUNT = 10;
constexpr const char *NAMES[COUNT] = {"Sine",     "Triangle", "Saw",   "Square", "Morph",
                                      "Wavefold", "FM",       "Sync",  "Swarm",  "Noise"};
// What TIMBRE and COLOR do per model (for the menu and the web page)
constexpr const char *TIMBRE_HELP[COUNT] = {"-", "-", "-", "-", "sine > tri > saw > square",
                                            "fold amount", "FM depth", "sync ratio", "detune", "cutoff"};
constexpr const char *COLOR_HELP[COUNT] = {"-", "-", "-", "pulse width", "brightness",
                                           "sine <> triangle", "FM ratio", "saw <> square", "side mix", "resonance"};

// polyBLEP: t = phase 0..1, dt = phase step per sample. A tiny correction around a jump.
inline float polyBlep(float t, float dt) {
  if (t < dt) {
    t /= dt;
    return t + t - t * t - 1.0f;
  }
  if (t > 1.0f - dt) {
    t = (t - 1.0f) / dt;
    return t * t + t + t + 1.0f;
  }
  return 0.0f;
}

// sine from a table (fast; sinf for every sample would be slow on the ESP32)
struct SineTable {
  static constexpr int N = 1024;
  float t[N + 1];
  SineTable() {
    for (int i = 0; i <= N; i++) t[i] = sinf(i * 6.2831853f / N);
  }
  float operator()(float ph) const {  // ph in cycles, any value
    ph -= floorf(ph);
    float x = ph * N;
    int i = (int)x;
    float f = x - i;
    return t[i] + (t[i + 1] - t[i]) * f;
  }
};
inline const SineTable &sine() {
  static SineTable s;
  return s;
}

inline float wrap(float x) { return x - floorf(x); }
inline float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

inline float sawBl(float ph, float dt) { return 2.0f * ph - 1.0f - polyBlep(ph, dt); }
inline float squareBl(float ph, float dt, float pw) {
  return (ph < pw ? 1.0f : -1.0f) + polyBlep(ph, dt) - polyBlep(wrap(ph - pw), dt);
}
inline float tri(float ph) { return 1.0f - 4.0f * fabsf(ph - 0.5f); }

// A triangle-shaped wavefolder: anything past +-1 is folded back in (like a Buchla-style folder)
inline float fold(float x) {
  float y = 0.25f * x + 0.25f;
  y -= floorf(y + 0.5f);
  return 4.0f * fabsf(y) - 1.0f;
}

// One oscillator. render() makes `n` samples of -1..+1 into out[].
class Osc {
 public:
  void reset() { *this = Osc(); }

  // hz = pitch, rate = samples per second, model 0..COUNT-1, timbre/color 0..1
  void render(float *out, int n, float hz, float rate, int model, float timbre, float color) {
    if (model < 0 || model >= COUNT) model = 0;
    if (model != model_) {  // a new model starts from a clean state
      ph2_ = ph3_ = 0;
      lp_ = bp_ = 0;
      model_ = model;
    }
    float dt = hz / rate;
    if (dt > 0.45f) dt = 0.45f;
    // glide the knobs across the block (Braids' ParameterInterpolation)
    float t0 = timbre_, c0 = color_;
    float dtT = (timbre - t0) / n, dtC = (color - c0) / n;
    const SineTable &S = sine();
    for (int i = 0; i < n; i++) {
      float T = t0 + dtT * (i + 1), C = c0 + dtC * (i + 1);
      float y = 0;
      switch (model) {
        case 0:
          y = S(ph_);
          break;
        case 1:
          y = tri(ph_);
          break;
        case 2:
          y = sawBl(ph_, dt);
          break;
        case 3:
          y = squareBl(ph_, dt, 0.5f + 0.45f * C);
          break;
        case 4: {  // Morph: sine > triangle > saw > square, COLOR = a soft low-pass
          float m = T * 3.0f, x;
          if (m < 1.0f) x = S(ph_) + (tri(ph_) - S(ph_)) * m;
          else if (m < 2.0f) x = tri(ph_) + (sawBl(ph_, dt) - tri(ph_)) * (m - 1.0f);
          else x = sawBl(ph_, dt) + (squareBl(ph_, dt, 0.5f) - sawBl(ph_, dt)) * (m - 2.0f);
          float k = 0.03f + 0.97f * C * C;  // COLOR 0 = dark, 1 = full brightness
          lp_ += (x - lp_) * k;
          y = lp_;
          break;
        }
        case 5: {  // Wavefold: a sine/triangle mix driven into the folder
          float x = S(ph_) + (tri(ph_) - S(ph_)) * C;
          y = fold(x * (1.0f + T * 6.0f));
          break;
        }
        case 6: {  // FM: a sine modulates the phase of another sine
          static const float RATIO[8] = {0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 5.0f, 7.0f};
          float ratio = RATIO[(int)(C * 7.99f)];
          float mod = S(ph2_);
          y = S(ph_ + T * T * 2.0f * mod);  // depth up to 2 cycles
          ph2_ = wrap(ph2_ + dt * ratio);
          break;
        }
        case 7: {  // Sync: a faster "slave" restarts at every cycle of the pitch
          float ratio = 1.0f + T * 7.0f;
          float sp = ph3_;
          float saw = 2.0f * sp - 1.0f, sq = sp < 0.5f ? 1.0f : -1.0f;
          y = saw + (sq - saw) * C;
          ph3_ += dt * ratio;
          if (ph3_ >= 1.0f) ph3_ -= floorf(ph3_);
          break;
        }
        case 8: {  // Swarm: three saws, two of them detuned
          float d = T * T * 0.04f;  // up to ~70 cents apart
          float a = sawBl(ph_, dt), b = sawBl(ph2_, dt * (1 + d)), c = sawBl(ph3_, dt * (1 - d));
          y = (a + (b + c) * C) / (1.0f + 2.0f * C) * 1.2f;
          ph2_ = wrap(ph2_ + dt * (1 + d));
          ph3_ = wrap(ph3_ + dt * (1 - d));
          break;
        }
        case 9: {  // Noise through a resonant filter (state-variable); TIMBRE = cutoff
          rnd_ = rnd_ * 1664525u + 1013904223u;
          float w = (int32_t)rnd_ * (1.0f / 2147483648.0f);
          float f = 0.01f + 0.6f * T * T, q = 1.0f - 0.9f * C;
          lp_ += f * bp_;
          float hp = w - lp_ - q * bp_;
          bp_ += f * hp;
          if (bp_ > 4) bp_ = 4;
          if (bp_ < -4) bp_ = -4;
          y = lp_ * 0.8f;
          break;
        }
      }
      ph_ += dt;
      if (ph_ >= 1.0f) {
        ph_ -= 1.0f;
        if (model == 7) ph3_ = ph_ * (1.0f + T * 7.0f);  // the sync: slave starts over
      }
      out[i] = y < -1.2f ? -1.2f : y > 1.2f ? 1.2f : y;
    }
    timbre_ = timbre;
    color_ = color;
  }

 private:
  float ph_ = 0, ph2_ = 0, ph3_ = 0;
  float lp_ = 0, bp_ = 0;
  float timbre_ = 0.5f, color_ = 0.5f;
  int model_ = 0;
  uint32_t rnd_ = 12345;
};

}  // namespace oscmodels
