// PC test for vcosweep.h:
//   g++ -std=c++17 -Iinclude tools/test_vcosweep.cpp -o test_vcosweep && ./test_vcosweep
#include "vcosweep.h"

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
  check(s.count(VcoSweep::Key::Ok) == 76 && s.count(VcoSweep::Key::OutOfRange) == 12, "76 keys measured, 12 out of range");
  check(std::fabs(s.worst()) < 0.05f, "no error anywhere");
  check(n * 0.25f < 180, "takes less than 3 minutes");

  Vco c3{130.81f, 0, 0};
  run(s, c3, -5, 5, clean);
  check(s.count(VcoSweep::Key::Ok) == 88, "tuned to C3 at 0 V: all 88 keys");
  run(s, Vco{}, 0, 10, clean);
  check(s.low() == 36 && s.high() == 108, "0..10 V: from the key at 0 V up to C8");

  Vco off{130.81f, 6, 10};
  run(s, off, -5, 5, clean);
  check(std::fabs(s.result(60).error - (6 - 10 * 261.6f / 4000 + 10 * 130.8f / 4000)) < 0.1f, "C4: 6 cents wide, a little HF loss");
  check(s.result(108).error > 19 && s.result(108).error < 21, "C8: 30 cents wide, 10 flat");
  // The correction in the file must put the key right: the pitch at the corrected voltage
  {
    const auto &r = s.result(108);
    float v = s.voltsOf(108) - r.error / 1200, want = s.zeroHz() * std::pow(2.0f, s.voltsOf(108));
    check(std::fabs(1200 * std::log2(off.at(v) / want)) < 0.3f, "with the correction C8 is in tune");
  }

  run(s, c3, -5, 5, [](VcoSweep &x, bool &valid, float &) { if (x.state() == VcoSweep::State::Keys && x.key() < 24) valid = false; });
  check(s.count(VcoSweep::Key::NoSignal) == 3 && s.count(VcoSweep::Key::Ok) == 85, "3 keys without signal, the rest is fine");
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
  check(lines == 4 + 88, "the file has a line for each of the 88 keys");
  check(f.find("60,C4,1.0000,261.6") != std::string::npos && f.size() < 8000, "C4 is in it at 1 V");
  printf(fails ? "%d FAILED\n" : "all vcosweep tests passed\n", fails);
  return fails;
}
