// PC test for samplemix.h:  g++ -std=c++17 -Iinclude tools/test_samplemix.cpp -o /tmp/ts && /tmp/ts
#include "samplemix.h"

#include <cassert>
#include <cstdio>
#include <vector>
using namespace sampler;

static void put32(std::vector<uint8_t> &f, uint32_t v) { for (int i = 0; i < 4; i++) f.push_back(v >> (8 * i)); }
static void put16(std::vector<uint8_t> &f, uint16_t v) { f.push_back(v); f.push_back(v >> 8); }
static void tag(std::vector<uint8_t> &f, const char *t) { f.insert(f.end(), t, t + 4); }

static std::vector<uint8_t> wav(int ch, int bits, uint32_t rate, uint32_t bytes, bool extra) {
  std::vector<uint8_t> f;
  tag(f, "RIFF"); put32(f, 0); tag(f, "WAVE");
  if (extra) { tag(f, "LIST"); put32(f, 5); for (int i = 0; i < 6; i++) f.push_back(0); }  // odd length + filler
  tag(f, "fmt "); put32(f, 16); put16(f, 1); put16(f, ch); put32(f, rate); put32(f, rate * ch * bits / 8);
  put16(f, ch * bits / 8); put16(f, bits);
  tag(f, "data"); put32(f, bytes);
  return f;
}

int main() {
  WavInfo w;
  auto f = wav(2, 24, 44100, 600, true);
  assert(parseWav(f.data(), f.size(), w) && w.channels == 2 && w.bits == 24 && w.rate == 44100);
  assert(w.dataAt == f.size() && w.dataLen == 600 && w.frameBytes() == 6);
  for (size_t n = 0; n < f.size(); n++) { WavInfo x; assert(!parseWav(f.data(), n, x)); }  // cut off: refused, no crash
  f[0] = 'X';
  assert(!parseWav(f.data(), f.size(), w));
  auto bad = wav(0, 16, 44100, 10, false);
  assert(!parseWav(bad.data(), bad.size(), w));

  // sample formats: the same value in each of them
  WavInfo m16; m16.channels = 1; m16.bits = 16;
  WavInfo m24 = m16; m24.bits = 24;
  WavInfo m8 = m16; m8.bits = 8;
  WavInfo st = m16; st.channels = 2;
  uint8_t h16[] = {0x00, 0xC0}, h24[] = {0, 0, 0xC0}, h8[] = {64}, s16[] = {0x00, 0x40, 0x00, 0xC0};
  assert(frameToMono(h16, m16) == -0.5f && frameToMono(h24, m24) == -0.5f && frameToMono(h8, m8) == -0.5f);
  assert(frameToMono(s16, st) == 0);  // left +0.5, right -0.5

  // conversion: the right length and pitch, whatever the rate
  for (uint32_t rate : {8000u, 20000u, 22050u, 44100u, 48000u, 96000u}) {
    Resampler r(rate);
    std::vector<float> out;
    for (uint32_t i = 0; i < rate; i++) r.put(sinf(6.2831853f * 200 * i / rate), [&](float x) { out.push_back(x); });
    assert(abs((int)out.size() - (int)RATE) <= 1);
    int up = 0;
    for (size_t i = 1; i < out.size(); i++) up += out[i - 1] < 0 && out[i] >= 0;
    assert(up >= 199 && up <= 201);
  }

  // the mixer
  std::vector<int16_t> s(1000, 16384);  // half level, 1000 samples
  Mixer mx;
  float a[32], b[32];
  assert(!mx.render(a, b, 32));  // nothing plays: silence
  mx.trigger(0, s.data(), 1000, 1.0f, 0, 0);
  assert(mx.render(a, b, 32) && a[5] == 0.5f && b[5] == 0 && mx.playing() == 1);
  mx.trigger(1, s.data(), 1000, 1.0f, 0, 2);
  mx.render(a, b, 32);
  assert(a[5] > 0.6f && a[5] < 1.0f && b[5] == 0.5f);  // the sum is rounded off, never above 1
  int blocks = 2;
  while (mx.render(a, b, 32)) assert(++blocks < 60);  // it stops by itself
  assert(blocks > 30);
  // an octave up is half as long
  mx.trigger(0, s.data(), 1000, 1.0f, 12, 0);
  blocks = 0;
  while (mx.playing()) { mx.render(a, b, 32); blocks++; }
  assert(blocks == 16);
  while (mx.render(a, b, 32)) {}
  // no jump bigger than a normal step when a pad is hit again, or when its memory goes away
  mx.trigger(0, s.data(), 1000, 1.0f, 0, 0);
  for (int k = 0; k < 8; k++) mx.render(a, b, 32);
  float before = a[31];
  std::vector<int16_t> zero(1000, 0);
  mx.trigger(0, zero.data(), 1000, 1.0f, 0, 0);
  mx.render(a, b, 32);
  assert(fabsf(a[0] - before) < 0.05f);
  // v3.24.1: the old hit fades out over 10 ms, in small steps
  float pk = 0;
  before = a[0];
  for (int k = 0; k < 10; k++) {
    for (int i = k ? 0 : 1; i < 32; i++) { pk = fmaxf(pk, fabsf(a[i] - before)); before = a[i]; }
    mx.render(a, b, 32);
  }
  assert(pk < 0.006f && a[0] == 0);
  // a bouncing gate (again within 5 ms) does not restart the pad, a real new hit does
  {
    std::vector<int16_t> ramp(20000);
    for (int i = 0; i < 20000; i++) ramp[i] = i;
    Mixer m2;
    m2.trigger(0, ramp.data(), 20000, 1.0f, 0, 0);
    m2.render(a, b, 32);
    m2.trigger(0, ramp.data(), 20000, 1.0f, 0, 0);
    m2.render(a, b, 32);
    assert(fabsf(a[0] * 32768 - 32) < 0.01f);
    for (int k = 0; k < 30; k++) {  // hits 6.4 ms apart, much faster than anyone plays: still smooth
      for (int q = 0; q < 4; q++) m2.render(a, b, 32);
      before = a[31];
      m2.trigger(0, ramp.data(), 20000, 1.0f, 0, 0);
      m2.render(a, b, 32);
      assert(fabsf(a[0] - before) < 0.01f);
    }
  }
  mx.trigger(0, s.data(), 1000, 1.0f, 0, 0);
  mx.render(a, b, 32);
  before = a[31];
  mx.forget(s.data());
  mx.render(a, b, 32);
  assert(mx.playing() == 0 && fabsf(a[0] - before) < 0.05f);

  // v3.27: pitch, length, envelope and drive, on a 200 Hz tone of 1 s
  {
    std::vector<int16_t> tone(20000);
    for (int i = 0; i < 20000; i++) tone[i] = (int16_t)(16000 * sinf(6.2831853f * 200 * i / 20000));
    auto play = [&](const Fx &fx) {
      Mixer m;
      m.trigger(0, tone.data(), 20000, 1.0f, fx, 0);
      std::vector<float> o;
      while (m.playing()) {
        m.render(a, b, 16);
        o.insert(o.end(), a, a + 16);
        assert(o.size() < 200000);
      }
      return o;
    };
    auto hz = [&](const std::vector<float> &o) {  // zero crossings between 0.1 s and the end
      int up = 0;
      for (size_t i = 2001; i < o.size() - 1000; i++) up += o[i - 1] < 0 && o[i] >= 0;
      return up / ((o.size() - 3000) / 20000.0f);
    };
    auto level = [](const std::vector<float> &o, int from, int n) {  // loudest in a piece
      float p = 0;
      for (int i = from; i < from + n; i++) p = fmaxf(p, fabsf(o[i]));
      return p;
    };
    Fx fx;
    fx.stretch = 2;
    auto o = play(fx);
    printf("stretch 2: %zu samples, %.1f Hz\n", o.size(), hz(o));
    assert(abs((int)o.size() - 40000) < 50 && fabsf(hz(o) - 200) < 3);
    for (int at = 2000; at < 38000; at += 500) assert(level(o, at, 200) > 0.42f && level(o, at, 200) < 0.52f);  // no dips
    float jump = 0;
    for (size_t i = 1; i < 39000; i++) jump = fmaxf(jump, fabsf(o[i] - o[i - 1]));
    assert(jump < 0.045f);  // a 200 Hz tone itself moves 0.031 per sample: no clicks
    fx.stretch = 0.5f;
    o = play(fx);
    assert(abs((int)o.size() - 10000) < 50 && fabsf(hz(o) - 200) < 5);
    fx = Fx{};
    fx.keep = true;
    fx.semis = 12;
    o = play(fx);
    printf("+12 st, same length: %zu samples, %.1f Hz\n", o.size(), hz(o));
    assert(abs((int)o.size() - 20000) < 50 && fabsf(hz(o) - 400) < 6);
    fx.semis = -12;
    o = play(fx);
    assert(abs((int)o.size() - 20000) < 50 && fabsf(hz(o) - 100) < 3);
    fx = Fx{};
    fx.attack = 100;
    fx.decay = 300;
    o = play(fx);
    assert(level(o, 0, 100) < 0.05f && level(o, 1950, 100) > 0.4f);
    assert(o.size() > 7900 && o.size() < 8100);  // 100 + 300 ms, then the pad is free again
    fx = Fx{};
    fx.drive = 1;
    o = play(fx);
    float sum = 0;
    for (int i = 2000; i < 12000; i++) sum += fabsf(o[i]) / 10000;
    assert(level(o, 2000, 1000) < 1.0f && sum > 0.7f);  // nearly a square wave
    Mixer m;  // change() while it plays
    m.trigger(0, tone.data(), 20000, 1.0f, Fx{}, 0);
    float was = 0, big = 0;
    for (int k = 0; k < 900; k++) {
      Fx f2;
      f2.keep = true;
      f2.semis = 12 * sinf(k * 0.02f);
      f2.stretch = 1.5f + sinf(k * 0.013f);
      m.change(0, f2);
      m.render(a, b, 16);
      for (int i = 0; i < 16; i++) { big = fmaxf(big, fabsf(a[i] - was)); was = a[i]; }
    }
    printf("moving pitch and length: biggest step %.3f\n", big);
    assert(big < 0.13f);
  }
  {  // v3.28 the limit: a third pad pushes the softest one out, without a jump
    static int16_t d[20000];
    for (int i = 0; i < 20000; i++) d[i] = (int16_t)(8000 * sinf(i * 0.05f));
    Mixer m;
    float a[16], b[16], last = 0, jump = 0;
    m.setLimit(2);
    for (int k = 0; k < 100; k++) {
      if (k == 0) m.trigger(0, d, 20000, 0.3f, 0, 0);
      if (k == 0) m.trigger(1, d, 20000, 0.9f, 0, 0);
      if (k == 40) m.trigger(2, d, 20000, 0.6f, 0, 0);
      m.render(a, b, 16);
      for (float x : a) {
        jump = fmaxf(jump, fabsf(x - last));
        last = x;
      }
    }
    assert(m.playing() == 0b110 && jump < 0.05f);
  }
  {  // v3.39: three outputs, and pads that go through the distortion
    static int16_t d[4000];
    for (auto &x : d) x = 6554;  // 0.2
    static Mixer m;
    float a[16], b[16], c[16];
    m.trigger(0, d, 4000, 1, 0, 4);  // only the CV jack
    m.trigger(1, d, 4000, 1, 0, 6);  // B + CV jack
    m.render(a, b, c, 16);
    assert(a[5] == 0 && fabsf(b[5] - 0.2f) < 1e-3f && fabsf(c[5] - 0.4f) < 1e-3f);
    distort::Set hard;
    hard.type = distort::Type::Hard;
    hard.drive = 1;
    hard.level = 0.5f;
    m.setDistortion(1 << 1, 0, hard);  // pad 2 -> distortion -> A
    for (int k = 0; k < 40; k++) m.render(a, b, c, 16);
    assert(fabsf(a[5] - 0.5f) < 0.01f && b[5] == 0 && fabsf(c[5] - 0.2f) < 1e-3f);
  }
  printf("all samplemix tests passed\n");
}
