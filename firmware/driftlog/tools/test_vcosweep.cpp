// PC test for vcosweep.h:
//   g++ -std=c++17 -Iinclude tools/test_vcosweep.cpp -o test_vcosweep && ./test_vcosweep
#include "vcosweep.h"
#include "vcotable.h"

// An oscillator: pitch at 0 V, scale error (cents per octave), flat at the top (cents at 4 kHz)
struct Vco {
  float hz0 = 65.6f, scale = 0, hf = 0;
  float at(float v) const {
    float hz = hz0 * std::pow(2.0f, v * (1 + scale / 1200));
    return hz * std::pow(2.0f, -hf * (hz / 4000) / 1200);
  }
};

int main() {
  int fails = 0;
  auto check = [&](bool ok, const char *what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) fails++;
  };
  // Runs a sweep. The first reading after a new voltage still has the old pitch in it.
  int n = 0;
  auto run = [&](VcoSweep &s, const Vco &v, float lo, float hi, auto &&spoil) {
    uint32_t seq = 100;
    s.start(lo, hi, seq);
    float prev = 0;
    for (n = 0; n < 5000; n++) {
      float now = s.volts(), hz = v.at((prev + now) / 2);
      prev = now;
      bool valid = true;
      spoil(s, valid, hz);
      if (s.feed(valid, hz, ++seq)) break;
    }
  };
  auto clean = [](VcoSweep &, bool &, float &) {};

  VcoSweep s;
  run(s, Vco{}, -5, 5, clean);
  check(s.state() == VcoSweep::State::Done, "a perfect oscillator: done");
  check(s.zeroKey() == 36, "65.6 Hz at 0 V = C2");
  check(s.low() == 21 && s.high() == 96, "-5..+5 V: A0 up to C7");
  check(s.count(VcoSweep::Key::Ok) == 75 && s.count(VcoSweep::Key::OutOfRange) == 12, "75 keys measured, 12 out of range");
  check(std::fabs(s.worst()) < 0.05f, "no error anywhere");
  check(n * 0.25f < 180, "takes less than 3 minutes");

  Vco c3{130.81f, 0, 0};
  run(s, c3, -5, 5, clean);
  check(s.count(VcoSweep::Key::Ok) == 87 && s.result(108).state == VcoSweep::Key::Clipped, "tuned to C3 at 0 V: 87 keys, C8 needs +5 V: clipped");
  run(s, Vco{}, 0, 10, clean);
  check(s.low() == 36 && s.high() == 108, "0..10 V: from the key at 0 V up to C8");
  check(s.refVolts() == 1 && s.zeroKey() == 36 && std::fabs(s.zeroHz() - 65.6f) < 0.01f, "0..10 V: reference at 1 V, C2 at 0 V worked out");
  check(s.result(36).state == VcoSweep::Key::Edge && s.result(36).hz > 65 && s.usable(37), "0..10 V: the key at 0 V is measured but not used");

  Vco off{130.81f, 6, 10};
  run(s, off, -5, 5, clean);
  check(std::fabs(s.result(60).error - (6 - 10 * 261.6f / 4000 + 10 * 130.8f / 4000)) < 0.1f, "C4: 6 cents wide, a little HF loss");
  check(s.result(107).error > 18 && s.result(107).error < 21, "B7: 29.5 cents wide, 10 flat");
  // The correction in the file must put the key right: the pitch at the corrected voltage
  {
    float add = 0;
    check(s.correction(107, add), "B7 has a correction");
    float v = s.voltsOf(107) + add, want = s.zeroHz() * std::pow(2.0f, s.voltsOf(107));
    check(std::fabs(1200 * std::log2(off.at(v) / want)) < 0.3f, "with the correction B7 is in tune");
  }

  run(s, c3, -5, 5, [](VcoSweep &x, bool &valid, float &) { if (x.state() == VcoSweep::State::Keys && x.key() < 24) valid = false; });
  check(s.count(VcoSweep::Key::NoSignal) == 3 && s.count(VcoSweep::Key::Ok) == 84, "3 keys without signal, the rest is fine");
  int k = 0;
  run(s, c3, -5, 5, [&](VcoSweep &x, bool &, float &hz) { if (x.state() == VcoSweep::State::Keys && x.key() == 70) hz *= ++k % 2 ? 1.01f : 1; });
  check(s.result(70).state == VcoSweep::Key::Unsteady, "a key that wobbles is not used");
  run(s, c3, -5, 5, [](VcoSweep &, bool &valid, float &) { valid = false; });
  check(s.state() == VcoSweep::State::Failed, "no signal at 0 V: failed");
  run(s, c3, -5, 5, [](VcoSweep &x, bool &, float &hz) { if (x.state() == VcoSweep::State::Again) hz *= 1.001f; });
  check(std::fabs(s.drift() - 1.73f) < 0.05f, "drift at the end is seen");

  std::string f = s.csv("test");
  int lines = 0;
  for (char ch : f) lines += ch == '\n';
  check(lines == 8 + 88, "the file has a line for each of the 88 keys");
  check(f.find("60,C4,1.0000,261.6") != std::string::npos && f.size() < 11000, "C4 is in it at 1 V");
  // v3.32 Jokke's measurement: the jack stops at 4.9895 V, so the top key is 12.6 cents flat
  {
    const float a = 65535 / 9.9895f;  // a calibration line that is a little too steep for +5 V
    auto dac = [a](float v) { return voctcode::toCode(a, 0, true, v); };
    check(dac(5).clip() == 1 && dac(5).code() == 65535 && dac(5).wanted > 65535, "+5 V clips, and it is seen before limiting");
    check(dac(4.95f).clip() == 0 && dac(-5).clip() == 0, "4.95 V and -5 V do not");
    check(voctcode::toCode(6553.6f, 0, false, 10).clip() == 1 && voctcode::toCode(6553.6f, -20, false, 0).clip() == -1, "0..10 V: both ends");
    check(std::fabs(voctcode::toVolts(a, 0, true, 65535) - 4.9895f) < 1e-4f, "the highest voltage is 4.9895");
    check(voctcode::nearLimit(4.96f, -5, 5) && !voctcode::nearLimit(4.95f, -5, 5) && voctcode::nearLimit(0.04f, 0, 10), "50 mV margin");
    uint32_t seq = 0;
    s.start(-5, 5, seq, dac);
    for (int i = 0; i < 5000; i++) if (s.feed(true, Vco{}.at(std::min(s.volts(), 4.9895f)), ++seq)) break;
    float x;
    check(s.result(96).state == VcoSweep::Key::Clipped && std::fabs(s.result(96).error + 12.6f) < 0.2f, "C7 at +5 V: marked, the -12.6 cents are kept");
    check(!s.correction(96, x) && std::fabs(s.worst()) < 0.1f, "no correction for it, and it does not count as the worst key");
    check(!s.octaveError(84, x) && s.octaveError(83, x) && std::fabs(x) < 0.1f, "C6-C7 is no octave pair, B5-B6 is");
    auto o = s.octaves();
    check(o.pairs == 63 && std::fabs(o.mean) < 0.05f && o.lowest > -0.1f, "octaves: 63 pairs, all right");
    std::string c = s.csv("clip");
    check(c.find(",,excluded: DAC clipped,,65535,") != std::string::npos && c.find(",high,5.00000\n") != std::string::npos, "the file says clipped, with the codes");
  }
  run(s, Vco{65.6f, 6, 0}, -5, 5, clean);
  check(std::fabs(s.octaves().mean - 6) < 0.05f && s.octaves(36, 47).pairs == 12, "6 cents too wide: every pair says so");
  // v3.33: 0 V = C4, a table from a raw sweep, and a sweep with it
  {
    Vco c4{261.6256f, 4, 12};
    run(s, c4, -5, 5, clean);
    check(s.count(VcoSweep::Key::Ok) == 88 && s.low() == 21 && s.high() == 108, "0 V = C4: all 88 keys, none left out");
    check(s.voltsOf(21) == -3.25f && s.voltsOf(108) == 4.0f, "A0 = -3.25 V, C8 = +4 V");
    VcoTable t;
    check(VcoTable::make(s, 60, true, true, t).empty() && t.fits(60, true, true), "the table is made");
    check(!t.fits(36, true, true) && !t.fits(60, false, true) && !t.fits(60, true, false), "another 0 V note, SW3 or jack: it does not fit");
    check(std::fabs(t.volts(4) * 1200 + s.result(108).error) < 0.02f, "C8 gets back what it was off");
    check(std::fabs(t.volts(1.5f / 12) - (t.volts(1 / 12.0f) + t.volts(2 / 12.0f)) / 2) < 1e-6f, "a bend: in between two keys");
    const float rawWorst = std::fabs(s.worst());
    uint32_t seq = 0;
    s.start(-5, 5, seq, nullptr, 0.05f, [&t](float v) { return t.volts(v); });
    for (int i = 0; i < 5000; i++) if (s.feed(true, c4.at(s.jackVolts()), ++seq)) break;
    check(rawWorst > 10 && std::fabs(s.worst()) < 0.2f, "sweep with the table: more than 10 cents became less than 0.2");
    check(!VcoTable::make(s, 60, true, true, t).empty(), "a corrected sweep can't become a table (it would count twice)");
    run(s, c4, -5, 5, clean);
    check(!VcoTable::make(s, 48, true, true, t).empty(), "tuned to another note than the 0 V note: refused");
    run(s, c4, -5, 5, [](VcoSweep &x, bool &valid, float &) { if (x.state() == VcoSweep::State::Keys && (x.key() == 50 || x.key() < 23)) valid = false; });
    VcoTable g;
    check(VcoTable::make(s, 60, true, true, g).empty() && std::abs(g.add100[29] - (g.add100[28] + g.add100[30]) / 2) <= 1, "a bad key is filled in from its neighbours");
    check(g.add100[0] == g.add100[2], "below the first good key: the same as that one");
    s.start(-5, 5, seq, nullptr, 1.5f);
    for (int i = 0; i < 5000; i++) if (s.feed(true, c4.at(s.volts()), ++seq)) break;
    check(s.result(108).state == VcoSweep::Key::Edge && s.usable(102) && !s.usable(103), "a wider margin leaves out more keys");
  }
  printf(fails ? "%d FAILED\n" : "all vcosweep tests passed\n", fails);
  return fails;
}
