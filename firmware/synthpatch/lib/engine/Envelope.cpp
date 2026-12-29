#include "Envelope.h"
#include "Hot.h"

#include <algorithm>

namespace synth {

Envelope::Envelope(std::string id) : Modulator(std::move(id)) {
  addParam(attack_);
  addParam(decay_);
  addParam(sustain_);
  addParam(release_);
  addParam(peak_);
}

void Envelope::gate(bool on) {
  // Retrigger starts from the current level, so there is no click when a new note comes
  // while the previous one is still releasing.
  if (on) stage_ = Stage::Attack;
  else if (stage_ != Stage::Idle) stage_ = Stage::Release;
}

bool Envelope::fall(float to, float seconds, float dt) {
  // Every step takes away the same PART of what is left. 4.6 = ln(100): after `seconds` 1 % is left.
  const float x = 4.6f * dt / seconds;
  level_ += (to - level_) * x / (1.0f + x);
  return level_ - to < 0.002f;
}

HOT float Envelope::tick(float dt) {
  // A new note often brings a new peak (velocity). When the note before it still sounds, that would
  // make the output jump: a click in the VCA. So it moves there with 0.5 V per ms.
  const float want = peak_.get(), most = 500.0f * dt;
  peakNow_ = level_ <= 0.0f ? want : std::clamp(want, peakNow_ - most, peakNow_ + most);
  // Linear segments: each stage moves the level at a fixed speed (1 / time per second).
  switch (stage_) {
    case Stage::Idle:
      level_ = 0.0f;
      break;
    case Stage::Attack:
      level_ += dt / attack_.get();
      if (level_ >= 1.0f) {
        level_ = 1.0f;
        stage_ = Stage::Decay;
      }
      break;
    case Stage::Decay:
      if (!natural_) level_ -= dt * (1.0f - sustain_.get()) / decay_.get();
      if (natural_ ? fall(sustain_.get(), decay_.get(), dt) : level_ <= sustain_.get()) {
        level_ = sustain_.get();
        stage_ = Stage::Sustain;
      }
      break;
    case Stage::Sustain:
      level_ = sustain_.get();  // follows the knob if sustain is changed while holding
      break;
    case Stage::Release:
      // Release time is defined from full level, like on most analog envelopes.
      if (!natural_) level_ -= dt / release_.get();
      if (natural_ ? fall(0.0f, release_.get(), dt) : level_ <= 0.0f) {
        level_ = 0.0f;
        stage_ = Stage::Idle;
      }
      break;
  }
  output_ = level_ * peakNow_;
  return output_;
}

const char *Envelope::stageName(Stage s) {
  switch (s) {
    case Stage::Idle: return "idle";
    case Stage::Attack: return "attack";
    case Stage::Decay: return "decay";
    case Stage::Sustain: return "sustain";
    case Stage::Release: return "release";
  }
  return "?";
}

}  // namespace synth
