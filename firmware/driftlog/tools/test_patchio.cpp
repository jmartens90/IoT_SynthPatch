// PC test for patchio.h:  g++ -std=c++17 -Iinclude tools/test_patchio.cpp -o /tmp/tp && /tmp/tp
#include "patchio.h"

#include <cassert>
#include <cstddef>
#include <cstdio>
#include <cstring>

int main() {
  patch::Settings a;
  a.out[2].mode = patch::OutMode::Envelope;
  a.out[2].attack = 0.005f;
  a.out[2].release = 1.25f;
  a.seq.note[3] = 60;
  a.clock.bpm = 133.5f;
  // Text round trip: write a patch file, read it into fresh defaults, same settings again.
  std::string txt = patchio::toText(a);
  patch::Settings b;
  int n = patchio::fromText(b, txt);
  assert(b.out[2].mode == patch::OutMode::Envelope);
  assert(fabsf(b.out[2].attack - 0.005f) < 1e-6f);
  assert(fabsf(b.out[2].release - 1.25f) < 1e-6f);
  assert(b.seq.note[3] == 60 && b.clock.bpm == 133.5f);
  assert(patchio::toText(b) == txt);
  printf("round trip ok, %d settings\n", n);
  // set(): clamps, rejects unknown names and non-numbers
  assert(patchio::set(b, "out1.mode", "99") && (int)b.out[0].mode == (int)patch::OutMode::COUNT - 1);
  assert(!patchio::set(b, "out17.mode", "1") && !patchio::set(b, "out9.jackkind", "1") && !patchio::set(b, "mod25.src", "1"));
  {  // v3.60: 16 modules and 24 cables, on 8 jacks
    using namespace patch;
    Settings t;
    const size_t before = patchio::toText(t).size();
    assert(patchio::toText(t).find("out9.rate") == std::string::npos);  // a module that is off is one line
    assert(patchio::set(t, "out16.mode", "2") && patchio::set(t, "out16.rate", "3.5") && patchio::set(t, "out16.gate", "107"));
    assert(patchio::set(t, "mod24.src", "1") && patchio::set(t, "mod24.to", "15") && patchio::set(t, "out3.jack", "16"));
    assert((int)t.module(15).mode == 2 && t.module(15).rate == 3.5f && jackModule(t.port[2].jackMod) == 15);
    assert(patchio::toText(t).size() > before);
    Settings u, copy;
    patchio::fromText(u, patchio::toText(t));
    assert(patchio::toText(u) == patchio::toText(t) && u.route(23).dst == 15 && u.module(15).trigger == trigHigh(15));
    copyPatchPart(copy, t, false);
    assert(copy.module(15).rate == 3.5f && copy.route(23).src == ModSrc::Cc);
    copyPatchPart(copy, Settings(), false);  // another patch: the extra modules are gone
    assert(copy.module(15).mode == OutMode::Off && copy.route(23).src == ModSrc::Off);
    t.module(15).mode = OutMode::Off;  // removed: the next one there starts with fresh knobs
    patchio::forgetUnused(t);
    assert(t.module(15).rate == ModuleCfg{}.out.rate && t.route(23).src == ModSrc::Cc && t.module(15).trigger == TRIG_NONE);
    // Away over the web or from the app: the other settings go along, whatever comes before or after it
    assert(patchio::set(t, "mod24.src", "0") && t.route(23).dst == ModRoute{}.dst);
    assert(patchio::set(t, "out9.rate", "7") && patchio::set(t, "out9.mode", "2") && t.module(8).rate == 7);
    assert(patchio::set(t, "out9.mode", "0") && t.module(8).rate == ModuleCfg{}.out.rate);
    assert(patchio::set(t, "mod24.to", "9") && patchio::set(t, "mod24.src", "1") && t.route(23).dst == 9);
    for (int m = 0; m < NUM_MODULES; m++) {
      assert(jackModule(jackValue(m)) == m && moduleOfSrc(modSrcOf(m)) == m);
      assert(moduleOfTrig(trigEor(m)) == m && moduleOfTrig(trigEoc(m)) == m && moduleOfTrig(trigHigh(m)) == m);
    }
    assert(jackModule(JACK_NOTHING) == -1 && jackModule(17) == -1 && moduleOfTrig(TRIG_CLKOUT1) == -1 && moduleOfTrig(TRIG_NONE) == -1);
    assert(modSrcOf(0) == ModSrc::Mod1 && trigEoc(0) == TRIG_EOC1 && jackValue(7) == 7);  // the old numbers stay
  }
  // internal cables (v3.10)
  assert(patchio::set(b, "mod2.src", "1") && b.mods[1].src == patch::ModSrc::Cc);
  assert(patchio::set(b, "mod2.cc", "74") && b.mods[1].cc == 74);
  assert(patchio::set(b, "mod2.amount", "-250") && b.mods[1].amount == -250.0f);
  assert(patchio::choicesJson().find("\"mod.src\":[\"Off\",\"MIDI CC\"") != std::string::npos);
  assert(patchio::choicesJson().find("mod2.") == std::string::npos);
  { patch::Settings t; patchio::set(t, "mod8.param", "3"); patch::Settings u; patchio::fromText(u, patchio::toText(t));
    assert(u.mods[7].param == patch::ModParam::Attack); }
  assert(!patchio::set(b, "clock.bpm", "fast"));
  assert(patchio::set(b, "seq.notes", "36,,48") && b.seq.note[0] == 36 && b.seq.note[1] == 0 && b.seq.note[2] == 48 &&
         b.seq.note[3] == 0);
  assert(patchio::set(b, "out4.attack_ms", "20") && fabsf(b.out[3].attack - 0.02f) < 1e-6f);
  // Windows line ends and comments in a file
  patch::Settings c;
  {  // v3.45.7 one LFO: an old free one keeps running, whatever trigger it had; a gated one keeps its trigger
    patch::Settings t;
    patchio::fromText(t, "out1.mode=1\nout1.gate=0\nout2.mode=2\nout2.gate=9\n");
    assert(t.out[0].mode == patch::OutMode::LfoGated && t.out[0].trigger == patch::TRIG_NONE);
    assert(t.out[1].mode == patch::OutMode::LfoGated && t.out[1].trigger == 9);
    patch::changeMode(t.out[0], 0, patch::OutMode::Envelope);
    assert(t.out[0].trigger == 0);  // an envelope needs one: its own gate jack
    patch::changeMode(t.out[1], 1, patch::OutMode::Gate);
    assert(t.out[1].trigger == 9);
  }
  assert(patchio::fromText(c, "# my patch\r\nclock.bpm=90\r\nnot.a.key=1\r\n") == 1 && c.clock.bpm == 90);
  assert(patchio::cleanName("  ../My Patch!*") == "My Patch");
  printf("json %zu bytes, choices %zu bytes\n", patchio::toJson(a).size(), patchio::choicesJson().size());
  {  // the short one, for the app: every single value, no notes or hits
    const std::string j = patchio::toJson(a, true);
    printf("short json %zu bytes\n", j.size());
    const std::string q = patchio::toJson(a, false, "seq");  // v3.52 both sequencers, with their notes
    printf("sequencers %zu bytes\n", q.size());
    assert(q.find("\"seq.notes\":[") != std::string::npos && q.find("\"seq2.b8\":[") != std::string::npos && q.find("clock.") == std::string::npos && q[1] == '"');
    assert(j.size() < patchio::toJson(a).size() && j.front() == '{' && j.back() == '}' && j.find(",,") == std::string::npos);
    assert(j.find("\"out8.level\":") != std::string::npos && j.find("\"btn8.func\":") != std::string::npos);
    assert(j.find("seq.notes") == std::string::npos && j.find("drum.1") == std::string::npos && j.find("seq.v1") == std::string::npos);
  }
  printf("%s\n", patchio::choicesJson().substr(0, 120).c_str());
  {  // v3.14 ports: defaults, set, text round trip, old files without them
    patch::Settings p;
    for (int i = 0; i < patch::NUM_OUT; i++) assert(p.port[i].jackMod == i && p.port[i].jackOut == 0 && p.port[i].level == 1.0f);
    assert(patchio::set(p, "out4.jack", "0") && patchio::set(p, "out4.jackout", "1"));
    assert(patchio::set(p, "out7.retrig", "25") && patchio::set(p, "out1.cycle", "1") && patchio::set(p, "out2.level", "0.5"));
    assert(patchio::set(p, "out3.jackout", "9") && p.port[2].jackOut == 3);  // clamped to the last output
    std::string t = patchio::toText(p);
    patch::Settings q;
    patchio::fromText(q, t.c_str());
    assert(q.port[3].jackMod == 0 && q.port[3].jackOut == 1 && q.port[6].retrig == 25 && q.port[0].cycle == 1);
    assert(fabsf(q.port[1].level - 0.5f) < 1e-6f);
    patch::Settings r;
    patchio::fromText(r, "out1.mode=3\n");  // a file from before v3.14: ports keep their defaults
    assert(r.port[0].jackMod == 0 && r.port[5].jackMod == 5 && r.port[0].retrig == 0);
    assert(std::string(patch::TRIG_NAMES[patch::TRIG_EOC1]) == "CV 1 end of cycle");
  }
  printf("all patchio tests passed\n");
}

// Every line of every built-in preset must be a known setting (catches typos in presets.h).
#include "bach.h"
#include "presets.h"
static struct PresetCheck {
  PresetCheck() {
    for (const auto &p : presets::LIST) {
      patch::Settings s;
      std::string t = p.text;
      int lines = 0;
      for (char c : t) lines += c == '\n';
      int ok = patchio::fromText(s, t);
      printf("preset %-15s %d/%d settings\n", p.name, ok, lines);
      // The song is not a setting (webpatch.cpp loads it), but a preset may only ask for the built-in one
      if (const size_t at = t.find("seq.song="); at != std::string::npos) {
        assert(t.substr(at + 9, t.find('\n', at) - at - 9) == bach::NAME);
        lines--;
      }
      assert(ok == lines);
    }
  }
} presetCheck;

// v3.23: sample pads and gate functions. The settings saved by older firmware are read into the
// start of the struct, so the places of what was there before must never change.
static_assert(offsetof(patch::Settings, rhythm) == 616 && offsetof(patch::Settings, button) == 808 &&
              offsetof(patch::Settings, seq2) == 840 && offsetof(patch::Settings, gateFn) == 864, "old settings moved");
static struct V323Check {
  V323Check() {
    patch::Settings s;
    assert(patchio::set(s, "pad3.trig", "44") && patchio::set(s, "gate5.func", "7"));
    std::string t = patchio::toText(s);
    patch::Settings r;
    patchio::fromText(r, t);
    assert(r.pads[2].trigger == 44 && r.gateFn[4].func == patch::BtnFunc::NextPatch);
    assert(patchio::choicesJson().find("\"gate.func\":[\"Mute") != std::string::npos);
    // v3.65: a patch with samples still loads. The samples are gone, the rest of it stays
    patchio::fromText(r, "osca.shape=3\nvoct.a=4\npad2.file=Snare\npad2.trig=3\nout7.jackkind=4\nout3.mode=3\n");
    assert(r.voct[0] == patch::VoctFunc::Nothing && r.pads[1].trigger == 3);
    assert(r.extra[6].jackKind == 0 && r.port[6].jackMod == patch::JACK_NOTHING && r.out[2].mode == (patch::OutMode)3);
    // the CV jack of a drum: one at a time, and a jack that did something else is taken over
    patch::Settings d;
    assert(patch::drumJack(d, 2) == -1);
    patch::setDrumJack(d, 2, 5);
    assert(patch::drumJack(d, 2) == 5);
    patch::setDrumJack(d, 2, 1);
    assert(patch::drumJack(d, 2) == 1 && d.extra[5].jackKind == 0);
    patch::setDrumJack(d, 2, -1);
    assert(patch::drumJack(d, 2) == -1);
  }
} v323Check;

// v3.24.3: loading a patch sets all the buttons and gate functions
static struct V3243Check {
  V3243Check() {
    using F = patch::BtnFunc;
    patch::Settings s;
    s.button[0].func = F::TapTempo;
    s.button[2].func = F::Mute;
    s.button[2].semis = 5;
    s.button[7].func = F::NextPatch;
    s.gateFn[1].func = F::SeqReset;
    s.gateFn[3].func = F::PrevPatch;
    patchio::applyControls(s, "btn2.func=4\n");  // says nothing about the others
    assert(s.button[0].func == F::Select && s.button[1].func == F::SeqRun);
    assert(s.button[2].func == F::Select && s.button[2].semis == 12 && s.gateFn[1].func == F::None);
    assert(s.button[7].func == F::NextPatch && s.gateFn[3].func == F::PrevPatch);  // the set goes on
    patchio::applyControls(s, "btn5.func=7\n");  // has its own Next: only that one
    assert(s.button[4].func == F::NextPatch && s.button[7].func == F::Select && s.gateFn[3].func == F::PrevPatch);
    patchio::applyControls(s, "btn1.func=0\nbtn5.func=10\ngate1.func=11\n");  // a saved patch without one
    assert(s.button[0].func == F::Mute && s.button[4].func == F::NextPatch);
    patchio::applyControls(s, "btn1.func=0\n");  // from before 3.23
    assert(s.button[0].func == F::Select);
  }
} v3243Check;

// v3.22: second sequencer and transpose buttons. Every setting that a patch file can hold must
// also travel through copyPatchPart (the web page's way in): change each one, copy, compare.
#include "sequencer.h"
static struct V322Check {
  V322Check() {
    patch::Settings a, b;
    int n = 0;
    patchio::forEachField(a, [&](const char *, const patchio::Field &f) {
      if (f.type == patchio::Field::Text) strcpy((char *)f.ptr, "My kick_2");
      else if (f.type == patchio::Field::Notes) ((uint8_t *)f.ptr)[2] = 77;
      else if (f.type == patchio::Field::F32) *(float *)f.ptr = f.max;
      else if (f.type == patchio::Field::Ms) *(float *)f.ptr = f.max / 1000;
      else *(uint8_t *)f.ptr = (uint8_t)f.max;
      n++;
    });
    patch::copyPatchPart(b, a, true);
    assert(patchio::toText(a) == patchio::toText(b));
    patch::Settings c;
    patch::copyPatchPart(c, a, false);
    assert(c.button[3].func == patch::BtnFunc::Select && c.button[3].semis == 12 && c.gateFn[3].func == patch::BtnFunc::None);
    patch::Settings d;
    assert(patchio::set(d, "seq2.on", "1") && patchio::set(d, "seq2.notes", "40,,45") && d.seq2.s.note[2] == 45);
    assert(patchio::set(d, "btn2.semis", "-7") && d.button[1].semis == -7);
    // two sequencers on one clock: their own length, and transpose moves the pitch
    TempoClock clk;
    clk.setBpm(120);
    Sequencer s1, s2;
    d.seq.steps = 3;
    d.seq2.s.steps = 5;
    d.seq2.s.div = d.seq.div;
    int max1 = 0, max2 = 0, differ = 0;
    for (int t = 0; t < 8000; t++) {
      clk.tick(0.001f, t, false);
      s1.tick(clk, d.seq, nullptr, {}, 0);
      s2.tick(clk, d.seq2.s, nullptr, {}, 7);
      max1 = s1.step() > max1 ? s1.step() : max1;
      max2 = s2.step() > max2 ? s2.step() : max2;
      differ += s1.step() != s2.step();
      if (s2.step() == 2 && s2.gate(0)) assert(s2.note(0) == 45 + 7);
    }
    assert(max1 == 2 && max2 == 4 && differ > 1000);
    printf("v3.22: %d settings survive copyPatchPart, two sequencers run apart\n", n);
  }
} v322Check;

// v3.25: drum lanes as text, and the settings of older firmware stay where they were
static struct V325Check {
  V325Check() {
    patch::Settings s;
    assert(patchio::set(s, "drum.3", "x--- x-|x"));
    assert(s.drum.hit[2][0] == 0b01010001 && patchio::toText(s).find("drum.3=x---x-x\n") != std::string::npos);
    std::string all(70, 'x');  // too long: only the 64 that exist
    assert(patchio::set(s, "drum.8", all) && patchio::toText(s).find("drum.8=" + std::string(64, 'x') + "\n") != std::string::npos);
    assert(patchio::toJson(s).find("\"drum.3\":\"x---x-x\"") != std::string::npos);
    assert(patchio::set(s, "drum.3", "") && s.drum.hit[2][0] == 0);
    assert(patchio::set(s, "pad1.trig", "61") && s.pads[0].trigger == patch::TRIG_DSEQ1 + 7);
    assert(offsetof(patch::Settings, drum) == offsetof(patch::Settings, pads) + sizeof(s.pads));
    printf("v3.25: drum lanes ok\n");
  }
} v325Check;

// v3.25.1: a trigger input can be empty; the retrigger list keeps one None (value 0)
static struct V3251Check {
  V3251Check() {
    patch::Settings s;
    assert(patchio::set(s, "out2.gate", "62") && s.out[1].trigger == patch::TRIG_NONE);
    assert(std::string(patch::TRIG_NAMES[patch::TRIG_NONE]) == "None");
    assert(patchio::set(s, "out2.retrig", "62") && s.port[1].retrig == patch::TRIG_DSEQ1 + 8);
    assert(patch::swings(patch::OutMode::SampleHold) && !patch::swings(patch::OutMode::Envelope));
    printf("v3.25.1: empty trigger ok\n");
  }
} v3251Check;

// v3.28: banks of the sequencers
static struct V328Check {
  V328Check() {
    patch::Settings s;
    assert(patchio::set(s, "seq.b3", "60,0,62") && patchio::set(s, "seq.b3steps", "3"));
    assert(patchio::set(s, "seq2.b5", "40") && patchio::set(s, "seq2.bank", "4") && s.seqBank[1].bank == 4);
    const patch::SeqCfg c = patch::seqWith(s, 0, 2);
    assert(c.steps == 3 && c.note[0] == 60 && c.note[1] == 0 && c.note[2] == 62 && c.div == s.seq.div);
    assert(patch::seqWith(s, 0, 0).note[0] == s.seq.note[0]);
    // next / previous skip the empty banks and go round
    assert(patch::bankStep(s, 0, 0, 1) == 2 && patch::bankStep(s, 0, 2, 1) == 0 && patch::bankStep(s, 0, 0, -1) == 2);
    // the button: sequencer 2 and the drums only count while they are on
    assert(patch::allStep(s, 0, 1) == 2 && patch::allStep(s, 2, 1) == 0);
    s.seq2.on = 1;
    assert(patch::allStep(s, 2, 1) == 4);
    s.drum.on = 1;
    assert(patchio::set(s, "pat4.1", "x") && patch::allStep(s, 2, 1) == 3);
    // an empty bank is empty text, and reads back as empty
    const std::string t = patchio::toText(s);
    assert(t.find("seq.b2=\n") != std::string::npos);
    patch::Settings r;
    r.seqBank[0].note[0][3] = 50;
    patchio::fromText(r, t);
    assert(patch::bankEmpty(r, 0, 1) && patch::bankNotes(r, 0, 2)[2] == 62);
    printf("v3.28: sequencer banks ok\n");
    // v3.28.2: "NaN" is not a number, so the old value stays
    s.rhythm[0].map = 0.25f;
    assert(!patchio::set(s, "rhythm1.map", "NaN") && s.rhythm[0].map == 0.25f);
  }
} v328Check;

// v3.38: the menus on the blocks, one output per module, sources straight to a jack
static struct V338Check {
  V338Check() {
    patch::Settings s;
    s.defaults();
    assert(patchio::set(s, "midi.cc12", "99") && s.io.cc[11] == 99);
    assert(patchio::set(s, "midi.note4", "60") && s.io.note[3] == 60);
    assert(patchio::set(s, "midi.pc2", "127") && s.io.pc[1] == 127);
    assert(patchio::set(s, "clock.out4", "8") && s.io.clk[3] == 8);
    assert(patchio::set(s, "out8.jackkind", "2") && patchio::set(s, "out8.jacksrc", "59"));
    assert(patchio::set(s, "out3.qscale", "12") && patchio::set(s, "out3.qkey", "11") && patchio::set(s, "out3.output", "3"));
    patch::Settings r;
    r.defaults();
    patchio::fromText(r, patchio::toText(s));  // a saved patch gives everything back
    assert(r.io.cc[11] == 99 && r.io.note[3] == 60 && r.io.pc[1] == 127 && r.io.clk[3] == 8);
    assert(r.extra[7].jackKind == 2 && r.extra[7].jackSrc == 59 && r.extra[2].qscale == 12 && r.extra[2].output == 3);
    r.defaults();  // an older patch does not have these: they go back to the usual values
    assert(r.extra[7].jackKind == 0 && r.io.cc[0] == 74);
    // only modules that make more than one signal have a choice
    assert(patch::outputChoices(patch::OutMode::Noise) == 1 && patch::outputChoices(patch::OutMode::Lfo) == 15);
    printf("v3.38: MIDI, clock and jack menus ok\n");
  }
} v338Check;
