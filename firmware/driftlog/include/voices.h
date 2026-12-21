// voices.h - turns MIDI notes into 1 or 2 "voices" (max 2-voice polyphony).
//
// A voice is what one oscillator plays: a note number, a gate (key held) and a velocity.
// V/oct A or B can follow a voice (its pitch), CV outputs can follow its gate / velocity or use
// it as the trigger of an envelope or gated LFO.
//
// Rules:
//  - 1 voice (mono): the last pressed key wins. Release it and the voice goes back to the key you
//    are still holding (like most mono synths), the gate only drops when no key is held.
//  - 2 voices: a new key takes a free voice. If both are busy, the voice that has played its note
//    the longest is "stolen". When you release a key while another (stolen) key is still held,
//    the freed voice goes back to that one.
//  - Every new note bumps `trigCount`, so an envelope restarts even if the gate stayed high
//    (legato playing in mono mode).
//
// Plain C++ with a fixed-size array (no new/delete, no std::vector): it runs inside the 1 kHz
// task, where allocating memory would be slow and could fragment the heap.
#pragma once
#include <stdint.h>

class VoiceAllocator {
 public:
  struct Voice {
    bool gate = false;
    uint8_t note = 60;
    uint8_t velocity = 0;
    uint32_t trigCount = 0;  // +1 at every new note on this voice
    uint32_t startedAt = 0;  // order counter, for "steal the oldest"
  };

  void setVoices(int n) {
    n = n < 1 ? 1 : (n > MAX_VOICES ? MAX_VOICES : n);
    if (n != voices_) {
      voices_ = n;
      allOff();
    }
  }
  int voices() const { return voices_; }
  const Voice &voice(int i) const { return v_[i < 0 ? 0 : (i >= MAX_VOICES ? MAX_VOICES - 1 : i)]; }
  bool anyGate() const { return v_[0].gate || (voices_ > 1 && v_[1].gate); }

  void noteOn(uint8_t note, uint8_t vel) {
    removeHeld(note);  // the same key twice (shouldn't happen): keep one entry
    if (nHeld_ < MAX_HELD) held_[nHeld_++] = {note, vel};
    // Already sounding on a voice? Restart it there.
    for (int i = 0; i < voices_; i++)
      if (v_[i].gate && v_[i].note == note) return start(i, note, vel);
    // A free voice: take the one that has been free the longest.
    int pick = -1;
    for (int i = 0; i < voices_; i++)
      if (!v_[i].gate && (pick < 0 || v_[i].startedAt < v_[pick].startedAt)) pick = i;
    // None free: steal the oldest note.
    if (pick < 0) {
      pick = 0;
      for (int i = 1; i < voices_; i++)
        if (v_[i].startedAt < v_[pick].startedAt) pick = i;
    }
    start(pick, note, vel);
  }

  void noteOff(uint8_t note) {
    removeHeld(note);
    for (int i = 0; i < voices_; i++) {
      if (!v_[i].gate || v_[i].note != note) continue;
      // Is a key still held that no voice is playing? Then this voice takes it over.
      int back = -1;
      for (int h = nHeld_ - 1; h >= 0 && back < 0; h--)
        if (!sounding(held_[h].note)) back = h;
      if (back >= 0) {
        v_[i].note = held_[back].note;  // pitch changes, gate stays high (legato)
        v_[i].velocity = held_[back].vel;
      } else {
        v_[i].gate = false;
      }
    }
  }

  void allOff() {
    nHeld_ = 0;
    for (auto &v : v_) v.gate = false;
  }

 private:
  static constexpr int MAX_VOICES = 2, MAX_HELD = 16;
  struct Held {
    uint8_t note, vel;
  };

  void start(int i, uint8_t note, uint8_t vel) {
    v_[i].gate = true;
    v_[i].note = note;
    v_[i].velocity = vel;
    v_[i].trigCount++;
    v_[i].startedAt = ++clock_;
  }
  bool sounding(uint8_t note) const {
    for (int i = 0; i < voices_; i++)
      if (v_[i].gate && v_[i].note == note) return true;
    return false;
  }
  void removeHeld(uint8_t note) {
    int j = 0;
    for (int i = 0; i < nHeld_; i++)
      if (held_[i].note != note) held_[j++] = held_[i];
    nHeld_ = j;
  }

  Voice v_[MAX_VOICES];
  Held held_[MAX_HELD];
  int nHeld_ = 0;
  int voices_ = 2;
  uint32_t clock_ = 0;
};
