// voices.h - turns MIDI notes into 1 to 4 "voices".
//
// A voice is what one oscillator plays: a note number, a gate (key held) and a velocity.
// V/oct A or B can follow a voice (its pitch), and so can a CV jack ("MIDI pitch"). CV outputs can follow its gate / velocity or use
// it as the trigger of an envelope or gated LFO.
//
// Rules:
//  - 1 voice (mono): the last pressed key wins. Release it and the voice goes back to the key you
//    are still holding (like most mono synths), the gate only drops when no key is held.
//  - 2 voices, low / high (v3.34, the default): voice 1 always plays the LOWEST key you hold and
//    voice 2 the HIGHEST. One key = both voices, so no note is ever missed. Keys in between are
//    silent until they become the lowest or the highest. Letting go of a chord is never exactly at
//    the same moment: a voice waits RELEASE_MS before it moves to a key that is still held, so
//    you don't hear it jump to the last finger.
//  - 2 voices in turn, or 4 voices (v3.35): a new key takes a free voice. If all are busy, the voice that has played its note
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

  static constexpr int MAX_VOICES = 4;
  static constexpr uint32_t RELEASE_MS = 40;

  // The setting midi.voices: 1 = mono, 2 = low / high, 3 = two in turn, 4 = four in turn
  void setMode(int m) {
    const bool split = m == 2;
    if (split != split_) allOff();
    split_ = split;
    setVoices(m >= 4 ? 4 : m >= 2 ? 2 : 1);
  }
  void setVoices(int n) {
    n = n < 1 ? 1 : (n > MAX_VOICES ? MAX_VOICES : n);
    if (n != voices_) {
      voices_ = n;
      allOff();
    }
  }
  int voices() const { return voices_; }
  const Voice &voice(int i) const { return v_[i < 0 ? 0 : (i >= MAX_VOICES ? MAX_VOICES - 1 : i)]; }
  bool anyGate() const {
    for (int i = 0; i < voices_; i++)
      if (v_[i].gate) return true;
    return false;
  }
  const Voice &newest() const {  // the voice that started last
    int n = 0;
    for (int i = 1; i < voices_; i++)
      if (v_[i].startedAt > v_[n].startedAt) n = i;
    return v_[n];
  }

  void noteOn(uint8_t note, uint8_t vel) {
    removeHeld(note);  // the same key twice (shouldn't happen): keep one entry
    if (nHeld_ < MAX_HELD) held_[nHeld_++] = {note, vel};
    if (split_ && pedal_ && v_[0].gate) {
      // The pedal holds what sounds. A key above the low voice goes to the high voice, else to
      // the low one: a bass note rings on while you play a melody over it.
      moveAt_ = 0;
      return start(note > v_[0].note ? 1 : 0, note, vel);
    }
    if (split_) {
      moveAt_ = 0;
      for (int i = 0; i < voices_; i++) {
        const Held w = extreme(i);
        if (w.note == note || !v_[i].gate) start(i, w.note, w.vel);
        else glide(i, w);
      }
      return;
    }
    // Already sounding on a voice? Restart it there.
    for (int i = 0; i < voices_; i++)
      if (v_[i].gate && v_[i].note == note) return start(i, note, vel);
    // A free voice: take the one that has been free the longest.
    int pick = -1;
    for (int i = 0; i < voices_; i++)
      if (!v_[i].gate && (pick < 0 || v_[i].startedAt < v_[pick].startedAt)) pick = i;
    // None free: first a note that only the pedal holds, the oldest one.
    for (int i = 0; pick < 0 && i < voices_; i++) {
      if (isHeld(v_[i].note)) continue;
      pick = i;
      for (int k = i + 1; k < voices_; k++)
        if (!isHeld(v_[k].note) && v_[k].startedAt < v_[pick].startedAt) pick = k;
    }
    // Else steal the oldest note.
    if (pick < 0) {
      pick = 0;
      for (int i = 1; i < voices_; i++)
        if (v_[i].startedAt < v_[pick].startedAt) pick = i;
    }
    start(pick, note, vel);
  }

  void noteOff(uint8_t note, uint32_t nowMs = 0) {
    removeHeld(note);
    if (pedal_) return;  // it rings on until the pedal comes up
    if (split_) {
      if (!nHeld_) {
        allOff();  // the pitch stays, for the release of the envelope
      } else if (!moveAt_ && (v_[0].note != extreme(0).note || v_[1].note != extreme(1).note)) {
        moveAt_ = (nowMs + RELEASE_MS) | 1;  // 0 means "nothing to do"
      }
      return;
    }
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

  bool pedalDown() const { return pedal_; }
  // v3.43 the sustain pedal (MIDI CC 64). Up = every note without a finger on its key stops.
  void pedal(bool down, uint32_t nowMs = 0) {
    if (down == pedal_) return;
    pedal_ = down;
    if (down) return;
    if (!nHeld_) return allOff();
    if (split_) {
      moveAt_ = (nowMs + RELEASE_MS) | 1;  // both voices go to the keys that are still held
      return;
    }
    for (int i = 0; i < voices_; i++)
      if (v_[i].gate && !isHeld(v_[i].note)) v_[i].gate = false;
  }

  // Every millisecond: is it time to move to the keys that are still held?
  void tick(uint32_t nowMs) {
    if (!moveAt_ || (int32_t)(nowMs - moveAt_) < 0) return;
    moveAt_ = 0;
    if (split_ && nHeld_)
      for (int i = 0; i < voices_; i++) glide(i, extreme(i));
  }

  void allOff() {
    nHeld_ = 0;
    moveAt_ = 0;
    for (auto &v : v_) v.gate = false;
  }

 private:
  static constexpr int MAX_HELD = 16;
  struct Held {
    uint8_t note, vel;
  };

  Held extreme(int voice) const {  // the lowest (voice 0) or highest (voice 1) key held
    Held e = held_[0];
    for (int i = 1; i < nHeld_; i++)
      if (voice ? held_[i].note > e.note : held_[i].note < e.note) e = held_[i];
    return e;
  }
  void glide(int i, const Held &k) {  // legato: the pitch changes, the envelope goes on
    if (v_[i].note == k.note) return;
    v_[i].note = k.note;
    v_[i].velocity = k.vel;
  }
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
  bool isHeld(uint8_t note) const {
    for (int i = 0; i < nHeld_; i++)
      if (held_[i].note == note) return true;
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
  bool split_ = false;
  bool pedal_ = false;
  uint32_t moveAt_ = 0;  // when to move after a key was let go
};
