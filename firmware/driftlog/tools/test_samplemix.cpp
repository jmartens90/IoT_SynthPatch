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
  printf("all samplemix tests passed\n");
}
