// PC test for patchio.h:  g++ -std=c++17 -Iinclude tools/test_patchio.cpp -o /tmp/tp && /tmp/tp
#include "patchio.h"

#include <cassert>
#include <cstdio>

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
  assert(!patchio::set(b, "out9.mode", "1"));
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
  assert(patchio::fromText(c, "# my patch\r\nclock.bpm=90\r\nnot.a.key=1\r\n") == 1 && c.clock.bpm == 90);
  assert(patchio::cleanName("  ../My Patch!*") == "My Patch");
  printf("json %zu bytes, choices %zu bytes\n", patchio::toJson(a).size(), patchio::choicesJson().size());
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
      assert(ok == lines);
    }
  }
} presetCheck;
