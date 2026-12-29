// patchio.h - a patch as text: every setting has a name ("out3.rate", "seq.notes", ...).
//
// Used for the web pages (JSON out, "name=value" in) and for the patch files on the flash
// (/patches/<name>.txt, one "name=value" per line). Because every value is stored by NAME and
// not as raw bytes, a patch file still loads after a firmware update that adds new settings:
// missing names keep their default, unknown names are skipped.
//
// What is in a patch: the 16 modules (mode, gate, LFO, envelope ...), what the two V/oct
// jacks do, MIDI, clock and sequencer. NOT in a patch: screen, WiFi and the VCO calibration
// direction, because those belong to the module, not to a sound.
//
// Plain C++ (no Arduino), so it can be tested on a PC: tools/test_patchio.cpp.
//
// C++ lesson: forEachField() is a "visitor". It walks over every setting once and calls the
// function you give it with the setting's name and a Field describing where it lives. toJson,
// set and toText all reuse that one list, so a new setting only has to be added in ONE place.
// The function parameter is a template (`class F`), so any lambda can be passed in.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <ctype.h>

#include <memory>
#include <cstring>
#include <string>

#include "joins.h"
#include "patch.h"
#include "rhythm.h"
#include "scale.h"

namespace patchio {

// A safe file name for a patch, song or sample: letters, digits, space, - and _, at most 24 characters.
inline std::string cleanName(const std::string &in) {
  std::string out;
  for (char c : in) {
    bool okc = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == ' ';
    if (okc && out.size() < 24) out += c;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  size_t first = out.find_first_not_of(' ');
  return first == std::string::npos ? "" : out.substr(first);
}

// Where one setting lives and what it may hold.
struct Field {
  enum Type : uint8_t { U8, I8, F32, Ms, Notes, Text, Steps, Hex } type;  // Ms: stored in seconds, written in ms. Steps: "x---x-x-"
  void *ptr;        // points INTO the Settings struct
  float min, max;   // allowed range (U8: index range, F32: value range, Text: max = size of the char array)
  const char *const *names = nullptr;  // for choices: the text for each index (for the web page)
};

template <class F>
void forEachField(patch::Settings &s, F f) {
  using namespace patch;
  char key[24];
  for (int i = 0; i < NUM_MODULES; i++) {
    OutCfg &o = s.module(i);
    auto k = [&](const char *name) {  // "out1.mode" ... "out16.sync". out1..out8 also hold what CV jack 1..8 plays
      snprintf(key, sizeof(key), "out%d.%s", i + 1, name);
      return key;
    };
    f(k("mode"), Field{Field::U8, &o.mode, 0, (float)OutMode::COUNT - 1, OUT_MODE_NAMES});
    f(k("gate"), Field{Field::U8, &o.trigger, 0, TRIG_COUNT - 1, TRIG_NAMES});
    f(k("shape"), Field{Field::U8, &o.shape, 0, 3, SHAPE_NAMES});
    f(k("div"), Field{Field::U8, &o.div, 0, DIV_COUNT - 1, DIV_NAMES});
    f(k("sync"), Field{Field::U8, &o.sync, 0, 1});
    f(k("rate"), Field{Field::F32, &o.rate, 0.01f, 50.0f});
    f(k("depth"), Field{Field::F32, &o.depth, 0.0f, 10.0f});
    f(k("offset"), Field{Field::F32, &o.offset, -5.0f, 5.0f});
    f(k("attack_ms"), Field{Field::Ms, &o.attack, 1.0f, 10000.0f});
    f(k("decay_ms"), Field{Field::Ms, &o.decay, 1.0f, 10000.0f});
    f(k("sustain"), Field{Field::F32, &o.sustain, 0.0f, 1.0f});
    f(k("release_ms"), Field{Field::Ms, &o.release, 1.0f, 10000.0f});
    f(k("peak"), Field{Field::F32, &o.peak, -5.0f, 10.0f});
    f(k("fixed"), Field{Field::F32, &o.fixedV, -5.0f, 10.0f});
    PortCfg &pc = s.ports(i);  // v3.14 ports: jack n plays ..., module n's retrigger / cycle / level
    if (i < NUM_OUT) {
      f(k("jack"), Field{Field::U8, &pc.jackMod, 0, NUM_MODULES, MODULE_NAMES});
      f(k("jackout"), Field{Field::U8, &pc.jackOut, 0, (float)JackOut::COUNT - 1, JACK_OUT_NAMES});
    }
    f(k("retrig"), Field{Field::U8, &pc.retrig, 0, TRIG_COUNT, RETRIG_NAMES});
    f(k("cycle"), Field{Field::U8, &pc.cycle, 0, 1});
    f(k("level"), Field{Field::F32, &pc.level, 0.0f, 1.0f});
    RhythmCfg &r = s.rhythmOf(i);  // v3.19 Euclid / Drums / Logic
    f(k("steps"), Field{Field::U8, &r.steps, 1, 32});
    f(k("hits"), Field{Field::U8, &r.hits, 0, 32});
    f(k("rotate"), Field{Field::U8, &r.rotate, 0, 31});
    f(k("ratchet"), Field{Field::U8, &r.ratchet, 1, 4});
    f(k("op"), Field{Field::U8, &r.op, 0, (float)rhythm::Op::COUNT - 1, rhythm::OP_NAMES});
    f(k("inb"), Field{Field::U8, &r.inB, 0, TRIG_COUNT - 1, TRIG_NAMES});
    f(k("voice"), Field{Field::U8, &r.voice, 0, rhythm::VOICES - 1, rhythm::VOICE_NAMES});
    f(k("chance"), Field{Field::F32, &r.chance, 0.0f, 1.0f});
    f(k("map"), Field{Field::F32, &r.map, 0.0f, 1.0f});
    f(k("fill"), Field{Field::F32, &r.fill, 0.0f, 1.0f});
    f(k("cmp_level"), Field{Field::F32, &r.level, -5.0f, 10.0f});
    ExtraCfg &x = s.extraOf(i);  // v3.38
    f(k("output"), Field{Field::U8, &x.output, 0, (float)JackOut::COUNT - 1, JACK_OUT_NAMES});
    f(k("fromzero"), Field{Field::U8, &x.fromZero, 0, 1});  // v3.42.1
    f(k("curve"), Field{Field::U8, &s.curveOf(i), 0, 1});  // v3.43
    f(k("noise"), Field{Field::U8, &x.noise, 0, (float)noise::Type::COUNT - 1, noise::TYPE_NAMES});
    f(k("wobble"), Field{Field::U8, &x.wobble, 0, (float)wobble::Type::COUNT - 1, wobble::TYPE_NAMES});
    f(k("qscale"), Field{Field::U8, &x.qscale, 0, scale::COUNT});
    f(k("qkey"), Field{Field::U8, &x.qkey, 0, 11, scale::KEY_NAMES});
    if (i >= NUM_OUT) continue;
    f(k("jackkind"), Field{Field::U8, &x.jackKind, 0, (float)JackKind::COUNT - 1, JACK_KIND_NAMES});
    f(k("jacksrc"), Field{Field::U8, &x.jackSrc, 0, 255});
  }
  f("voct.a", Field{Field::U8, &s.voct[0], 0, (float)VoctFunc::COUNT - 1, VOCT_FUNC_NAMES});
  f("voct.b", Field{Field::U8, &s.voct[1], 0, (float)VoctFunc::COUNT - 1, VOCT_FUNC_NAMES});
  f("midi.channel", Field{Field::U8, &s.midi.channel, 0, 16});
  f("midi.voices", Field{Field::U8, &s.midi.voices, 1, 4});
  f("midi.zeronote", Field{Field::U8, &s.midi.zeroNote, 0, 127});
  f("midi.bend", Field{Field::U8, &s.midi.bendRange, 0, 24});
  f("midi.glide", Field{Field::F32, &s.glide.ms, 0.0f, 2000.0f});  // v3.42
  f("midi.glide_always", Field{Field::U8, &s.glide.always, 0, 1});
  f("midi.driftcorr", Field{Field::U8, &s.midi.driftCorr, 0, 1});
  // v3.38 the outputs with a menu: "midi.cc1" ... "midi.pc2", "clock.out1" ...
  auto many = [&](const char *name, uint8_t *v, int n, float max, const char *const *names) {
    for (int i = 0; i < n; i++) {
      snprintf(key, sizeof(key), "%s%d", name, i + 1);
      f(key, Field{Field::U8, &v[i], 0, max, names});
    }
  };
  many("midi.cc", s.io.cc, NUM_CC_OUT, 127, nullptr);
  many("midi.note", s.io.note, NUM_NOTE_OUT, 127, nullptr);
  many("midi.pc", s.io.pc, NUM_PC_OUT, 127, nullptr);
  many("clock.out", s.io.clk, NUM_CLK_OUT, DIV_COUNT - 1, DIV_NAMES);
  f("midi.pcload", Field{Field::U8, &s.io.pcLoad, 0, 1});
  f("dist.on", Field{Field::U8, &s.dist.on, 0, 1});  // v3.39
  f("dist.type", Field{Field::U8, &s.dist.type, 0, (float)distort::Type::COUNT - 1, distort::TYPE_NAMES});
  f("dist.out", Field{Field::U8, &s.dist.out, 0, 7, PAD_OUT_NAMES});
  f("dist.pads", Field{Field::U8, &s.dist.pads, 0, 255});
  f("dist.drive", Field{Field::F32, &s.dist.drive, 0.0f, 1.0f});
  f("dist.mix", Field{Field::F32, &s.dist.mix, 0.0f, 1.0f});
  f("dist.level", Field{Field::F32, &s.dist.level, 0.0f, 1.0f});
  f("dist.drive_in", Field{Field::U8, &s.dist.src, 0, (float)ModSrc::COUNT - 1, MOD_SRC_NAMES});
  f("dist.drive_amt", Field{Field::F32, &s.dist.amt, -1.0f, 1.0f});
  f("clock.source", Field{Field::U8, &s.clock.source, 0, (float)ClockSrc::COUNT - 1, CLOCK_SRC_NAMES});
  f("clock.bpm", Field{Field::F32, &s.clock.bpm, 20.0f, 300.0f});
  f("seq.steps", Field{Field::U8, &s.seq.steps, 1, SEQ_LONG});
  f("seq.div", Field{Field::U8, &s.seq.div, 0, DIV_COUNT - 1, DIV_NAMES});
  f("seq.gate", Field{Field::U8, &s.seq.gateLen, 5, 100});
  f("seq.source", Field{Field::U8, &s.seq.source, 0, 1, SEQ_SOURCE_NAMES});
  f("seq.direction", Field{Field::U8, &s.play.direction, 0, 3, SEQ_DIR_NAMES});
  f("seq.keytranspose", Field{Field::U8, &s.play.keyTranspose, 0, 1});
  f("seq.transpose", Field{Field::I8, &s.play.transpose, -24, 24});
  f("seq.notes", Field{Field::Notes, s.seq.note, 0, 127});
  Seq2Cfg &q2 = s.seq2;  // v3.22 second sequencer
  f("seq2.on", Field{Field::U8, &q2.on, 0, 1});
  f("seq2.steps", Field{Field::U8, &q2.s.steps, 1, SEQ_LONG});
  f("seq2.div", Field{Field::U8, &q2.s.div, 0, DIV_COUNT - 1, DIV_NAMES});
  f("seq2.gate", Field{Field::U8, &q2.s.gateLen, 5, 100});
  f("seq2.direction", Field{Field::U8, &q2.direction, 0, 3, SEQ_DIR_NAMES});
  f("seq2.transpose", Field{Field::I8, &q2.transpose, -24, 24});
  f("seq2.notes", Field{Field::Notes, q2.s.note, 0, 127});
  DrumSeqCfg &d = s.drum;  // v3.25 drum sequencer: "drum.1" ... "drum.8" are the lanes, x = a hit
  f("drum.on", Field{Field::U8, &d.on, 0, 1});
  f("drum.steps", Field{Field::U8, &d.steps, 1, DRUM_STEPS});
  f("drum.div", Field{Field::U8, &d.div, 0, DIV_COUNT - 1, DIV_NAMES});
  f("drum.pads", Field{Field::U8, &d.pads, 0, 1});
  f("drum.recbeats", Field{Field::U8, &d.recBeats, 0, 64});
  f("drum.recnew", Field{Field::U8, &d.recNew, 0, 1, REC_MODE_NAMES});
  for (int i = 0; i < NUM_PADS; i++) {
    snprintf(key, sizeof(key), "drum.%d", i + 1);
    f(key, Field{Field::Steps, d.hit[i], 0, 1});
  }
  for (int i = 0; i < 2; i++) {  // v3.26 the sequencers' inputs: "seq.run", "seq2.dir_in" ...
    SeqPortCfg &sp = s.seqPort[i];
    auto k = [&](const char *name) {
      snprintf(key, sizeof(key), "%s.%s", i ? "seq2" : "seq", name);
      return key;
    };
    f(k("run"), Field{Field::U8, &sp.run, 0, TRIG_COUNT - 1, TRIG_NAMES});
    f(k("dir_in"), Field{Field::U8, &sp.dir, 0, TRIG_COUNT - 1, TRIG_NAMES});
    f(k("reset"), Field{Field::U8, &sp.reset, 0, TRIG_COUNT - 1, TRIG_NAMES});
    f(k("start"), Field{Field::U8, &sp.cont, 0, 1, SEQ_START_NAMES});
  }
  for (int i = 0; i < 2; i++) {  // v3.28 their banks: "seq.bank", "seq.next", "seq.b2" (notes), "seq.b2steps" ...
    SeqBankCfg &sb = s.seqBank[i];
    const char *q = i ? "seq2" : "seq";
    snprintf(key, sizeof(key), "%s.next", q);
    f(key, Field{Field::U8, &sb.next, 0, TRIG_COUNT - 1, TRIG_NAMES});
    snprintf(key, sizeof(key), "%s.prev", q);
    f(key, Field{Field::U8, &sb.prev, 0, TRIG_COUNT - 1, TRIG_NAMES});
    snprintf(key, sizeof(key), "%s.bank", q);
    f(key, Field{Field::U8, &sb.bank, 0, SEQ_BANKS - 1});
    for (int b = 1; b < SEQ_BANKS; b++) {
      snprintf(key, sizeof(key), "%s.b%d", q, b + 1);
      f(key, Field{Field::Notes, sb.note[b - 1], 0, 127});
      snprintf(key, sizeof(key), "%s.b%dsteps", q, b + 1);
      f(key, Field{Field::U8, &sb.steps[b - 1], 1, SEQ_LONG});
    }
    // v3.44 steps 17..64 of bank n ("seq.x1") and how hard every step is played ("seq.v1"), as hex
    SeqMoreCfg &sm = s.seqMore[i];
    for (int b = 0; b < SEQ_BANKS; b++) {
      snprintf(key, sizeof(key), "%s.x%d", q, b + 1);
      f(key, Field{Field::Hex, sm.note[b], 0, (float)sizeof(sm.note[b])});
      snprintf(key, sizeof(key), "%s.v%d", q, b + 1);
      f(key, Field{Field::Hex, sm.vel[b], 0, (float)sizeof(sm.vel[b])});
    }
    snprintf(key, sizeof(key), "%s.to_midi", q);
    f(key, Field{Field::U8, &sm.toMidi, 0, 1});
    snprintf(key, sizeof(key), "%s.rec_bars", q);
    f(key, Field{Field::U8, &sm.recBars, 1, 16});
    snprintf(key, sizeof(key), "%s.rec_div", q);
    f(key, Field{Field::U8, &sm.recDiv, 0, DIV_COUNT - 1, DIV_NAMES});
  }
  DrumBankCfg &bk = s.bank;  // v3.26 drum sequencer: inputs, and patterns 2..8 ("pat2.1" = lane 1)
  f("drum.next", Field{Field::U8, &bk.next, 0, TRIG_COUNT - 1, TRIG_NAMES});
  f("drum.prev", Field{Field::U8, &bk.prev, 0, TRIG_COUNT - 1, TRIG_NAMES});
  f("drum.mutemode", Field{Field::U8, &bk.muteMode, 0, 1, MUTE_MODE_NAMES});
  f("drum.mutes", Field{Field::U8, &bk.mutes, 0, 255});
  f("drum.pattern", Field{Field::U8, &bk.pattern, 0, DRUM_PATTERNS - 1});
  for (int i = 0; i < NUM_PADS; i++) {
    snprintf(key, sizeof(key), "drum.mute%d", i + 1);
    f(key, Field{Field::U8, &bk.mute[i], 0, TRIG_COUNT - 1, TRIG_NAMES});
  }
  for (int p = 1; p < DRUM_PATTERNS; p++) {
    snprintf(key, sizeof(key), "pat%d.steps", p + 1);
    f(key, Field{Field::U8, &bk.steps[p - 1], 1, DRUM_STEPS});
    for (int i = 0; i < NUM_PADS; i++) {
      snprintf(key, sizeof(key), "pat%d.%d", p + 1, i + 1);
      f(key, Field{Field::Steps, bk.hit[p - 1][i], 0, 1});
    }
  }
  f("joins", Field{Field::Hex, (uint8_t *)s.join, 0, (float)sizeof(s.join)});  // v3.58 pairs: 1 + input, source
  f("clock.beats", Field{Field::U8, &s.bar.beats, 1, 16});
  f("scale.key", Field{Field::U8, &s.scale.key, 0, 11, scale::KEY_NAMES});
  f("scale.type", Field{Field::U8, &s.scale.type, 0, scale::COUNT - 1, scale::SCALE_NAMES});
  f("scale.midi", Field{Field::U8, &s.scale.snapMidi, 0, 1});
  f("scale.seq", Field{Field::U8, &s.scale.snapSeq, 0, 1});
  // v3.16 gate inputs as clock / reset / run, and the audio-in trigger level
  f("gatein.clock", Field{Field::U8, &s.gatein.clock, 0, 8, GATE_SEL_NAMES});
  f("gatein.div", Field{Field::U8, &s.gatein.div, 0, DIV_COUNT - 1, DIV_NAMES});
  f("gatein.reset", Field{Field::U8, &s.gatein.reset, 0, 8, GATE_SEL_NAMES});
  f("gatein.run", Field{Field::U8, &s.gatein.run, 0, 8, GATE_SEL_NAMES});
  f("audio.threshold", Field{Field::F32, &s.gatein.audioThr, 0.05f, 10.0f});
  for (int i = 0; i < NUM_MODS; i++) {  // internal cables: "mod1.src" ... "mod24.amount"
    ModRoute &m = s.route(i);
    auto k = [&](const char *name) {
      snprintf(key, sizeof(key), "mod%d.%s", i + 1, name);
      return key;
    };
    f(k("src"), Field{Field::U8, &m.src, 0, (float)ModSrc::COUNT - 1, MOD_SRC_NAMES});
    f(k("cc"), Field{Field::U8, &m.cc, 0, 127});
    f(k("to"), Field{Field::U8, &m.dst, 0, NUM_MODULES - 1, CV_NAMES});
    f(k("param"), Field{Field::U8, &m.param, 0, (float)ModParam::COUNT - 1, MOD_PARAM_NAMES});
    f(k("amount"), Field{Field::F32, &m.amount, -10000.0f, 10000.0f});
  }
  for (int i = 0; i < NUM_OUT; i++) {  // v3.20 panel buttons: "btn1.func" ... "btn8.func"
    snprintf(key, sizeof(key), "btn%d.func", i + 1);
    f(key, Field{Field::U8, &s.button[i].func, 0, (float)BtnFunc::COUNT - 1, BTN_FUNC_NAMES});
    snprintf(key, sizeof(key), "btn%d.semis", i + 1);  // v3.22: how far a Transpose button moves
    f(key, Field{Field::I8, &s.button[i].semis, -24, 24});
    snprintf(key, sizeof(key), "gate%d.func", i + 1);  // v3.23: the gate inputs, same functions
    f(key, Field{Field::U8, &s.gateFn[i].func, 0, (float)BtnFunc::COUNT - 1, BTN_FUNC_NAMES});
    snprintf(key, sizeof(key), "gate%d.semis", i + 1);
    f(key, Field{Field::I8, &s.gateFn[i].semis, -24, 24});
  }
  for (int i = 0; i < NUM_PADS; i++) {  // v3.23 sample pads: "pad1.file" ... "pad8.level"
    SampleCfg &p = s.pads[i];
    auto k = [&](const char *name) {
      snprintf(key, sizeof(key), "pad%d.%s", i + 1, name);
      return key;
    };
    f(k("file"), Field{Field::Text, p.file, 0, (float)SAMPLE_NAME_MAX});
    f(k("trig"), Field{Field::U8, &p.trigger, 0, TRIG_COUNT - 1, TRIG_NAMES});
    f(k("out"), Field{Field::U8, &p.out, 0, 7, PAD_OUT_NAMES});
    f(k("semis"), Field{Field::I8, &p.semis, -24, 24});
    f(k("level"), Field{Field::F32, &p.level, 0.0f, 1.0f});
    PadFxCfg &x = s.padFx[i];  // v3.27
    f(k("stretch"), Field{Field::F32, &x.stretch, 0.25f, 4.0f});
    f(k("attack"), Field{Field::F32, &x.attack, 0.0f, 2000.0f});
    f(k("decay"), Field{Field::F32, &x.decay, 5.0f, PAD_DECAY_MAX});
    f(k("drive"), Field{Field::F32, &x.drive, 0.0f, 1.0f});
    f(k("keep"), Field{Field::U8, &x.keep, 0, 1});
    f(k("solo"), Field{Field::U8, &x.solo, 0, 1});
    for (int n = 0; n < PAD_INS; n++) {
      snprintf(key, sizeof(key), "pad%d.%s_in", i + 1, PAD_IN_KEYS[n]);
      f(key, Field{Field::U8, &x.src[n], 0, (float)ModSrc::COUNT - 1, MOD_SRC_NAMES});
      snprintf(key, sizeof(key), "pad%d.%s_amt", i + 1, PAD_IN_KEYS[n]);
      f(key, Field{Field::F32, &x.amt[n], -PAD_IN_MAX[n], PAD_IN_MAX[n]});
    }
  }
}

// One value as text: "3", "1.25", "36,48,0,..."
inline std::string valueText(const Field &fd) {
  char b[16];
  switch (fd.type) {
    case Field::Text: return (const char *)fd.ptr;
    case Field::Steps: {  // up to the last hit: a lane without hits is empty text
      std::string out, gap;
      for (int i = 0; i < patch::DRUM_STEPS; i++) {
        gap += ((uint8_t *)fd.ptr)[i >> 3] >> (i & 7) & 1 ? 'x' : '-';
        if (gap.back() == 'x') {
          out += gap;
          gap.clear();
        }
      }
      return out;
    }
    case Field::U8: return std::to_string(*(uint8_t *)fd.ptr);
    case Field::I8: return std::to_string(*(int8_t *)fd.ptr);
    case Field::F32: snprintf(b, sizeof(b), "%g", *(float *)fd.ptr); return b;
    case Field::Ms: snprintf(b, sizeof(b), "%g", roundf(*(float *)fd.ptr * 10000.0f) / 10.0f); return b;
    case Field::Hex: {  // two digits per byte, without the zeros at the end
      const uint8_t *p = (const uint8_t *)fd.ptr;
      int n = (int)fd.max;
      while (n && !p[n - 1]) n--;
      std::string out;
      for (int i = 0; i < n; i++) {
        snprintf(b, sizeof(b), "%02x", p[i]);
        out += b;
      }
      return out;
    }
    case Field::Notes: {
      std::string out;
      bool any = false;
      for (int i = 0; i < patch::SEQ_MAX; i++) {
        any |= ((uint8_t *)fd.ptr)[i] != 0;
        out += (i ? "," : "") + std::to_string(((uint8_t *)fd.ptr)[i]);
      }
      return any ? out : "";  // v3.28: only rests = empty text, so empty banks take no room
    }
  }
  return "";
}

// Change one setting from text. Out-of-range values are clamped, so a typo can't put a
// mode number into the struct that the engine doesn't know. false = unknown name or no number.
inline bool set(patch::Settings &s, const std::string &key, const std::string &value) {
  bool found = false, ok = false;
  forEachField(s, [&](const char *name, const Field &fd) {
    if (found || key != name) return;
    found = true;
    auto clampf = [&](float v) { return v < fd.min ? fd.min : v > fd.max ? fd.max : v; };
    char *end = nullptr;
    if (fd.type == Field::Text) {  // only letters, digits, space, - and _: safe as a file name
      snprintf((char *)fd.ptr, (size_t)fd.max, "%s", cleanName(value).c_str());
      ok = true;
      return;
    }
    if (fd.type == Field::Steps) {  // x = hit, - or . = none; spaces and | are only for the eye
      uint8_t *bits = (uint8_t *)fd.ptr;
      for (int i = 0; i < patch::DRUM_STEPS / 8; i++) bits[i] = 0;
      int i = 0;
      for (char ch : value) {
        if (ch == ' ' || ch == '|') continue;
        if (i >= patch::DRUM_STEPS) break;
        if (ch == 'x' || ch == 'X') bits[i >> 3] |= 1 << (i & 7);
        i++;
      }
      ok = true;
      return;
    }
    if (fd.type == Field::Hex) {
      auto digit = [](char ch) { return ch >= '0' && ch <= '9' ? ch - '0' : (ch | 32) >= 'a' && (ch | 32) <= 'f' ? (ch | 32) - 'a' + 10 : 0; };
      for (size_t i = 0; i < (size_t)fd.max; i++)
        ((uint8_t *)fd.ptr)[i] = i * 2 + 1 < value.size() ? (uint8_t)(digit(value[i * 2]) << 4 | digit(value[i * 2 + 1])) : 0;
      ok = true;
      return;
    }
    if (fd.type == Field::Notes) {  // "36,48,0,43" - fewer than 16 = the rest become rests
      uint8_t *n = (uint8_t *)fd.ptr;
      const char *p = value.c_str();
      for (int i = 0; i < patch::SEQ_MAX; i++) {
        long v = strtol(p, &end, 10);
        n[i] = end == p ? 0 : (uint8_t)clampf((float)v);
        p = *end == ',' ? end + 1 : end;
      }
      ok = true;
      return;
    }
    float v = strtof(value.c_str(), &end);
    // v3.60 a module 9..16 or cable 9..24 that goes away takes its other settings along (see unused() below): nobody
    // is told about them any more, so they may not come back by surprise
    if (fd.ptr && v == 0 && fd.type == Field::U8 && *(uint8_t *)fd.ptr) {
      for (auto &m : s.more)
        if (fd.ptr == &m.out.mode) m = patch::ModuleCfg{};
      for (auto &c : s.mods2)
        if (fd.ptr == &c.src) c = patch::ModRoute{};
    }
    // Not a number. strtof() also reads the text "NaN" as one, and no limit stops a NaN: it slips
    // through every comparison, and as an array index it points anywhere
    if (end == value.c_str() || v != v) return;
    if (fd.type == Field::U8) *(uint8_t *)fd.ptr = (uint8_t)(clampf(v) + 0.5f);
    else if (fd.type == Field::I8) *(int8_t *)fd.ptr = (int8_t)lroundf(clampf(v));
    else if (fd.type == Field::Ms) *(float *)fd.ptr = clampf(v) / 1000.0f;
    else *(float *)fd.ptr = clampf(v);
    ok = true;
  });
  return ok;
}

// v3.60 Nothing worth telling: a setting of a module 9..16 that is off, or of a cable 9..24 that isn't there.
// Only its first line ("out9.mode", "mod9.src") goes along. Whoever reads it has the defaults for the rest.
inline bool unused(const patch::Settings &s, const char *name) {
  int n = 0, at = 0;
  if (sscanf(name, "out%d.%n", &n, &at) == 1 && at && n > patch::FIRST_MODULES)
    return s.module(n - 1).mode == patch::OutMode::Off && std::strcmp(name + at, "mode") != 0;
  if (sscanf(name, "mod%d.%n", &n, &at) == 1 && at && n > patch::FIRST_MODS)
    return s.route(n - 1).src == patch::ModSrc::Off && std::strcmp(name + at, "src") != 0;
  return false;
}

// A module that was switched off on the module's own menu: its knobs go back to the defaults, as they do in set()
inline void forgetUnused(patch::Settings &s) {
  for (auto &m : s.more)
    if (m.out.mode == patch::OutMode::Off) m = patch::ModuleCfg{};
}

// The patch file: "name=value" lines.
inline std::string toText(patch::Settings &s) {
  std::string out;
  forEachField(s, [&](const char *name, const Field &fd) {
    if (!unused(s, name)) out += std::string(name) + "=" + valueText(fd) + "\n";
  });
  return out;
}

// Reads a patch file over `s` (start from defaults for a clean load). Returns how many
// settings were recognised.
inline int fromText(patch::Settings &s, const std::string &text) {
  int n = 0;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t nl = text.find('\n', pos);
    if (nl == std::string::npos) nl = text.size();
    std::string line = text.substr(pos, nl - pos);
    pos = nl + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();  // a file edited on Windows
    size_t eq = line.find('=');
    if (eq == std::string::npos || line[0] == '#') continue;  // # = comment
    if (set(s, line.substr(0, eq), line.substr(eq + 1))) n++;
  }
  patch::mergeLfo(s);  // at the end: the old trigger comes after the mode
  joins::tidy(s);
  return n;
}

// Loads a patch text over `s`, with all 8 buttons and all 8 gate functions coming from the patch.
// What the patch does not mention goes to its normal function (button = Select its CV, gate =
// Trigger only), so nothing of the last patch stays behind. One exception: a button that steps to
// the next (or previous) patch keeps doing that when the new patch has no such button itself.
// Otherwise the first patch without one would be the end of your set.
inline int applyControls(patch::Settings &s, const std::string &text) {
  using F = patch::BtnFunc;
  patch::ButtonCfg before[2][patch::NUM_OUT];  // [0] = buttons, [1] = gate inputs
  auto at = [&](int g, int b) -> patch::ButtonCfg & { return g ? s.gateFn[b] : s.button[b]; };
  for (int b = 0; b < patch::NUM_OUT; b++)
    for (int g = 0; g < 2; g++) {
      before[g][b] = at(g, b);
      at(g, b) = patch::ButtonCfg{};
      if (g) at(g, b).func = F::None;
    }
  int n = fromText(s, text);
  // A patch saved before v3.23 lists "Mute" for every button you never touched: that is now "Select"
  if (text.find("btn1.func=") != std::string::npos && text.find("gate1.func=") == std::string::npos)
    for (auto &b : s.button)
      if (b.func == F::Mute) b.func = F::Select;
  for (F f : {F::NextPatch, F::PrevPatch}) {
    bool has = false;
    for (int b = 0; b < patch::NUM_OUT; b++) has |= s.button[b].func == f || s.gateFn[b].func == f;
    for (int b = 0; b < patch::NUM_OUT && !has; b++)
      for (int g = 0; g < 2; g++)
        if (before[g][b].func == f) at(g, b) = before[g][b];
  }
  return n;
}

// For the web page: {"out1.mode":3, ..., "seq.notes":[36,48,...]}
// short = without the notes and hits of the sequencers (v3.51): the app doesn't show those, and over
// Bluetooth they would take longer than everything else together.
// part = only the settings whose name starts with this ("seq" = both sequencers with all their notes, v3.52)
inline std::string toJson(patch::Settings &s, bool shortOne = false, const char *part = "") {
  std::string out = "{";
  forEachField(s, [&](const char *name, const Field &fd) {
    if (shortOne && (fd.type == Field::Notes || fd.type == Field::Steps || fd.type == Field::Hex) && std::strcmp(name, "joins")) return;
    if (std::strncmp(name, part, std::strlen(part)) != 0) return;
    if (unused(s, name)) return;
    if (out.size() > 1) out += ",";
    std::string v = valueText(fd);
    out += "\"" + std::string(name) + "\":" + (fd.type == Field::Notes  ? "[" + v + "]"
                                                : fd.type == Field::Text || fd.type == Field::Steps || fd.type == Field::Hex ? "\"" + v + "\""
                                                                         : v);
  });
  return out + "}";
}

// The lists of choice names, for the web page's drop-down menus: {"out1.mode":["Off","LFO",...],...}
// Only the first output's keys are listed ("out.mode"), the other 7 use the same lists.
inline std::string choicesJson() {
  auto own = std::make_unique<patch::Settings>();  // almost 4 KB: not on the stack
  patch::Settings &s = *own;
  std::string out = "{";
  forEachField(s, [&](const char *name, const Field &fd) {
    if (!fd.names) return;
    std::string key = name;
    for (const char *grp : {"out", "mod", "btn", "gate", "pad"}) {  // "out1.mode" -> "out.mode", "mod1.src" -> "mod.src"
      std::string g = grp;
      if (key.rfind(g, 0) == 0 && key.size() > g.size() && isdigit((unsigned char)key[g.size()])) {
        if (key.rfind(g + "1.", 0) != 0) return;  // only the first one's list
        key = g + key.substr(g.size() + 1);
      }
    }
    if (out.size() > 1) out += ",";
    out += "\"" + key + "\":[";
    for (int i = (int)fd.min; i <= (int)fd.max; i++) out += std::string(i > fd.min ? "," : "") + "\"" + fd.names[i] + "\"";
    out += "]";
  });
  return out + "}";
}

}  // namespace patchio
