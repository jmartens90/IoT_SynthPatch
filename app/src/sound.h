// sound.h - makes a sound from the phone fit for the SD card of the module: mono, 20 kHz, at most 4 s.
// The same as the web page does with a file you add there, and with two things that recordings of a phone
// need: the silence at the start goes (else a drum comes too late), and a quiet sound gets louder.
//
// It uses the firmware's own samplemix.h to read a WAV and to change its rate. No Qt in here.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "samplemix.h"

struct Sound {
  std::vector<float> mono;  // -1..+1
  uint32_t rate = 0;        // 0 = could not be read
};

inline Sound readWav(const uint8_t *b, size_t len) {
  Sound s;
  sampler::WavInfo w;
  if (!sampler::parseWav(b, len, w) || w.dataAt >= len) return s;
  const size_t fb = w.frameBytes(), end = w.dataAt + std::min<size_t>(w.dataLen, len - w.dataAt);
  for (size_t at = w.dataAt; at + fb <= end; at += fb) s.mono.push_back(sampler::frameToMono(b + at, w));
  s.rate = w.rate;
  return s;
}

// "" = there is nothing to hear in it
inline std::string toCard(const Sound &s) {
  if (!s.rate || s.mono.empty()) return "";
  std::vector<float> x;
  sampler::Resampler rs(s.rate);
  for (float v : s.mono) rs.put(v, [&](float y) { x.push_back(std::isfinite(y) ? y : 0); });
  float top = 0;
  for (float v : x) top = std::max(top, std::fabs(v));
  if (top < 0.001f) return "";
  // starts 2 ms before the first thing that is louder than 2 % of the loudest
  size_t from = 0;
  while (std::fabs(x[from]) < top * 0.02f) from++;
  from -= std::min<size_t>(from, sampler::RATE / 500);
  const size_t n = std::min<size_t>(x.size() - from, sampler::MAX_LEN), fade = std::min<size_t>(n, sampler::RATE / 100);
  std::string f;
  auto put = [&](uint32_t v, int bytes) { while (bytes--) f += char(v & 255), v >>= 8; };  // lowest byte first
  f += "RIFF", put(uint32_t(36 + n * 2), 4), f += "WAVEfmt ";
  put(16, 4), put(1, 2), put(1, 2), put(sampler::RATE, 4), put(sampler::RATE * 2, 4), put(2, 2), put(16, 2);
  f += "data", put(uint32_t(n * 2), 4);
  for (size_t i = 0; i < n; i++) {
    const float end = n - i <= fade ? float(n - 1 - i) / fade : 1;  // no click at the end
    put(uint16_t(sampler::toInt16(x[from + i] * end * 0.95f / top)), 2);
  }
  return f;
}
