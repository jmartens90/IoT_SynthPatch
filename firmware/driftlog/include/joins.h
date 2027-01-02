// joins.h - more than one cable into the same trigger input (v3.58).
//
// Every trigger input already has a setting with its cable ("out1.gate", "seq.run" ...). The cables that come
// on top of that one are in Settings::join: 12 for the whole patch, each with an input and a trigger source.
// They work like an OR: the input is on while at least one of its cables is on. And when a new one comes in
// while another is still high, the input fires again. Otherwise a held gate would swallow the others.
//
// Plain C++, PC-testable: tools/test_joins.cpp. The phone app uses the first half too.
#pragma once
#include <stdint.h>

#include <string>

#include "patch.h"

namespace joins {

// The inputs, numbered. IN_TRIG + 2 = the trigger of module 3, IN_SEQ + 5 = "run" of sequencer 2 ...
enum : uint8_t { IN_TRIG = 0, IN_B = 8, IN_RETRIG = 16, IN_PAD = 24, IN_SEQ = 32, IN_DRUM = 42, IN_MUTE = 44, IN_CLOCK = 52,
                IN_MORE = 55,  // v3.60: trigger, B and restart of modules 9..16
                IN_COUNT = 79 };
constexpr int inTrig(int m) { return m < 8 ? IN_TRIG + m : IN_MORE + m - 8; }
constexpr int inB(int m) { return m < 8 ? IN_B + m : IN_MORE + m; }
constexpr int inRetrig(int m) { return m < 8 ? IN_RETRIG + m : IN_MORE + m + 8; }
// Which module an input belongs to (-1 = none), and which of its three: 0 trigger, 1 B, 2 restart
constexpr int moduleOf(int in) { return in >= 0 && in < IN_PAD ? in & 7 : in >= IN_MORE && in < IN_COUNT ? 8 + ((in - IN_MORE) & 7) : -1; }
constexpr int portOf(int in) { return (in < IN_PAD ? in : in - IN_MORE) >> 3; }

// The name of the setting that holds the first cable of this input
inline std::string keyOf(int in) {
  static const char *const SEQ[] = {"run", "dir_in", "reset", "next", "prev"}, *const CLK[] = {"clock", "reset", "run"};
  const std::string n = std::to_string((in & 7) + 1);
  if (const int m = moduleOf(in); m >= 0) {
    static const char *const PORT[] = {".gate", ".inb", ".retrig"};
    return "out" + std::to_string(m + 1) + PORT[portOf(in)];
  }
  if (in < IN_SEQ) return "pad" + n + ".trig";
  if (in < IN_DRUM) return (in - IN_SEQ < 5 ? "seq." : "seq2.") + std::string(SEQ[(in - IN_SEQ) % 5]);
  if (in < IN_MUTE) return in == IN_DRUM ? "drum.next" : "drum.prev";
  if (in < IN_CLOCK) return "drum.mute" + std::to_string(in - IN_MUTE + 1);
  return std::string("gatein.") + CLK[in - IN_CLOCK];
}
inline int inOf(const std::string &key) {  // -1 = not a trigger input
  for (int i = 0; i < IN_COUNT; i++)
    if (keyOf(i) == key) return i;
  return -1;
}

// The setting itself. Restart and the clock inputs count from 1, because 0 is "no cable" there
inline uint8_t &setting(patch::Settings &s, int in) {
  if (const int m = moduleOf(in); m >= 0) {
    const int p = portOf(in);
    return p == 0 ? s.module(m).trigger : p == 1 ? s.rhythmOf(m).inB : s.ports(m).retrig;
  }
  if (in < IN_SEQ) return s.pads[in - IN_PAD].trigger;
  if (in < IN_DRUM) {
    const int q = (in - IN_SEQ) / 5;
    patch::SeqPortCfg &p = s.seqPort[q];
    patch::SeqBankCfg &b = s.seqBank[q];
    uint8_t *const at[] = {&p.run, &p.dir, &p.reset, &b.next, &b.prev};
    return *at[(in - IN_SEQ) % 5];
  }
  if (in < IN_MUTE) return in == IN_DRUM ? s.bank.next : s.bank.prev;
  if (in < IN_CLOCK) return s.bank.mute[in - IN_MUTE];
  return in == IN_CLOCK ? s.gatein.clock : in == IN_CLOCK + 1 ? s.gatein.reset : s.gatein.run;
}
inline bool fromOne(int in) { return (in >= IN_CLOCK && in < IN_MORE) || (moduleOf(in) >= 0 && portOf(in) == 2); }
inline uint8_t first(patch::Settings &s, int in) {
  const uint8_t v = setting(s, in);
  return !fromOne(in) ? v : v ? v - 1 : patch::TRIG_NONE;
}
inline void setFirst(patch::Settings &s, int in, uint8_t src) { setting(s, in) = !fromOne(in) ? src : src == patch::TRIG_NONE ? 0 : src + 1; }

// Can this input have more than one cable now? A MIDI pitch module follows one voice, and the clock takes gate jacks only
inline bool takes(const patch::Settings &s, int in, uint8_t src) {
  if (in < 0 || in >= IN_COUNT || src >= patch::TRIG_COUNT || src == patch::TRIG_NONE || (in >= IN_CLOCK && in < IN_MORE && src > 7)) return false;
  using patch::OutMode;
  if (const int from = patch::moduleOfTrig(src); from >= 0 && s.module(from).mode == OutMode::Off) return false;  // it is gone
  const int me = moduleOf(in);
  if (me < 0) return true;
  const OutMode m = s.module(me).mode;
  if (portOf(in) == 0) return patch::usesTrigger(m) && m != OutMode::MidiPitch;
  if (portOf(in) == 1) return m == OutMode::Logic && s.rhythmOf(me).op <= 4;  // AND, OR, XOR, NAND, NOR have an input B
  return m == OutMode::Envelope || m == OutMode::LfoGated;
}

// After every change: a cable that can't be there goes, and when the first cable of an input is taken out the
// next one takes its place. So an input without a first cable never has others. True = something changed.
inline bool tidy(patch::Settings &s) {
  bool changed = false;
  for (int k = 0; k < patch::NUM_JOINS; k++) {
    patch::JoinCfg &j = s.join[k];
    if (!j.to) continue;
    const int in = j.to - 1;
    bool gone = !takes(s, in, j.src);
    if (!gone && first(s, in) == patch::TRIG_NONE) {
      setFirst(s, in, j.src);
      gone = true;
    }
    gone = gone || first(s, in) == j.src;
    for (int i = 0; i < k; i++) gone = gone || (s.join[i].to == j.to && s.join[i].src == j.src);
    if (!gone) continue;
    j = patch::JoinCfg{};
    changed = true;
  }
  return changed;
}

// The inputs while it runs. scan() once per tick, then in() for every input with the level of its first cable.
class Inputs {
 public:
  // level(src, in) = is that source on now, again[src] = it fired again without going low
  template <typename L>
  void scan(const patch::Settings &s, L level, const bool *again) {
    for (int i = 0; i < IN_COUNT; i++) has_[i] = high_[i] = fire_[i] = false;
    for (int k = 0; k < patch::NUM_JOINS; k++) {
      const patch::JoinCfg &j = s.join[k];
      if (!j.to || j.to > IN_COUNT || j.src >= patch::TRIG_COUNT) {
        was_[k] = false;
        continue;
      }
      const int in = j.to - 1;
      const bool now = level(j.src, in);
      has_[in] = true;
      high_[in] |= now;
      if ((now && !was_[k]) || again[j.src]) fire_[in] = true, last_[in] = j.src;
      was_[k] = now;
    }
  }
  bool has(int in) const { return has_[in]; }
  bool high(int in, bool own) const { return own || (has_[in] && high_[in]); }  // for inputs where only on or off counts

  // For inputs that listen to the moment something goes on. If one cable comes in while another is still high,
  // the input goes low for one tick (1 ms) first, so there is a new edge to see.
  bool edges(int in, bool own) {
    if (!has_[in]) return out_[in] = own;
    const bool up = fire_[in] || (own && !own_[in]);
    own_[in] = own;
    const bool level = own || high_[in] || late_[in];
    late_[in] = false;
    if (level && up && out_[in]) {
      late_[in] = true;
      return out_[in] = false;
    }
    return out_[in] = level;
  }
  // For the trigger of a module: it can start again without that gap. src = whose velocity counts
  bool module(int in, bool own, bool &again, uint8_t &src) {
    if (!has_[in]) {
      voice_[in] = src;
      return own;
    }
    if (own && (!own_[in] || again)) voice_[in] = src;
    if (fire_[in]) voice_[in] = last_[in];
    again = again || fire_[in] || (own && !own_[in]);
    own_[in] = own;
    src = voice_[in] < patch::TRIG_COUNT ? voice_[in] : src;
    return own || high_[in];
  }
  uint8_t last(int in) const { return last_[in]; }
  bool fired(int in) const { return has_[in] && fire_[in]; }

 private:
  bool has_[IN_COUNT] = {}, high_[IN_COUNT] = {}, fire_[IN_COUNT] = {}, own_[IN_COUNT] = {}, out_[IN_COUNT] = {}, late_[IN_COUNT] = {};
  bool was_[patch::NUM_JOINS] = {};
  uint8_t last_[IN_COUNT] = {}, voice_[IN_COUNT] = {};
};

}  // namespace joins
