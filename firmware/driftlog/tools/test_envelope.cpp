// PC test of the envelope's natural curve (v3.43): g++ -Iinclude -I../synthpatch/lib/engine tools/test_envelope.cpp
#include <cmath>
#include <cstdio>

#include "../../synthpatch/lib/engine/Envelope.cpp"
#include "../../synthpatch/lib/engine/Modulator.cpp"

static int fails = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)

static float run(synth::Envelope &e, int ms) {
  float v = 0;
  for (int i = 0; i < ms; i++) v = e.tick(0.001f);
  return v;
}

int main() {
  synth::Envelope e("e");
  e.setParam("attack", 0.002f);
  e.setParam("decay", 1.0f);
  e.setParam("sustain", 0.0f);
  e.setParam("release", 0.1f);
  e.setParam("peak", 5.0f);
  e.gate(true);
  CHECK(run(e, 3) > 4.9f);
  CHECK(std::fabs(run(e, 499) - 2.5f) < 0.1f);  // straight: half the time = half the voltage
  e.setNatural(true);
  e.toZero();
  e.gate(true);
  run(e, 2);
  CHECK(std::fabs(run(e, 150) - 2.5f) < 0.15f);  // natural: half is gone after 0.15 x decay
  CHECK(std::fabs(run(e, 850) - 0.05f) < 0.03f);  // 1 % left after the decay time
  run(e, 1000);
  CHECK(e.stage() == synth::Envelope::Stage::Sustain && run(e, 1) == 0.0f);  // it arrives, and at exactly 0
  e.gate(false);
  run(e, 5);
  CHECK(e.stage() == synth::Envelope::Stage::Idle);
  // A key let go early: the release starts where the note is, no jump
  e.gate(true);
  float before = run(e, 100), after = (e.gate(false), run(e, 1));
  CHECK(after < before && before - after < 0.3f);
  CHECK(run(e, 150) < 0.02f);
  e.setParam("decay", 0.001f);  // the shortest time must not overshoot
  e.gate(true);
  for (int i = 0; i < 50; i++) CHECK(e.tick(0.001f) >= 0.0f);
  // v3.45.1 a harder note while the one before it still sounds: the voltage never jumps
  synth::Envelope h("h");
  h.setParam("attack", 0.006f);
  h.setParam("decay", 5.0f);
  h.setParam("sustain", 0.0f);
  h.setParam("peak", 1.0f);
  h.gate(true);
  float last = run(h, 100), jump = 0, top = 0;
  h.setParam("peak", 5.0f);
  h.gate(true);
  for (int i = 0; i < 30; i++) {
    const float v = h.tick(0.001f);
    jump = std::fmax(jump, std::fabs(v - last));
    top = std::fmax(top, v);
    last = v;
  }
  CHECK(jump < 0.6f && top > 4.9f);
  printf(fails ? "%d checks failed\n" : "all envelope tests passed\n", fails);
  return fails != 0;
}
