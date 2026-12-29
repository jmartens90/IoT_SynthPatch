// The drawing of a voltage: what does this envelope, wave or pattern look like?
//
// It is worked out from the settings, not measured. The time axis is not to scale: an attack of 1 ms next
// to a release of 5 s would be invisible, and you have to be able to tap on it.
#include <algorithm>
#include <cmath>

#include "rhythm.h"
#include "rig.h"
#include "rig_id.h"

using namespace patch;

namespace rig {

constexpr int POINTS = 160;
constexpr float PI2 = 6.2831853f;

// Always the same "random" number -1..1 for the same i: a drawing must not change while you look
static float chance(int i) {
  const float x = std::sin((float)i * 12.9898f + 4.1f) * 43758.547f;
  return 2 * (x - std::floor(x)) - 1;
}
static float smooth(float x, float every) {  // from one random point to the next, without corners
  const int i = (int)std::floor(x / every);
  float s = x / every - (float)i;
  s = s * s * (3 - 2 * s);
  return chance(i) + (chance(i + 1) - chance(i)) * s;
}
static float wave(int shape, float x) {
  const float p = x - std::floor(x);
  switch (shape) {
    case 1: return p < 0.25f ? 4 * p : p < 0.75f ? 2 - 4 * p : 4 * p - 4;
    case 2: return 2 * p - 1;
    case 3: return p < 0.5f ? 1.0f : -1.0f;
    default: return std::sin(PI2 * p);
  }
}

Curve Rig::curve(const std::string &id) {
  const Id d = parse(id);
  Curve c;
  int m = -1, jack = -1;
  if (d.kind == 'j') jack = d.n, m = moduleOf(d.n);
  else if (d.kind == 'm') m = d.n;
  else if (d.kind == 'v') m = voctModule(s_.voct[d.n]);
  if (m < 0) {
    if (d.kind != 'j' || s_.extra[d.n].jackKind != (uint8_t)JackKind::Gate) return c;
    c.lo = 0, c.hi = outMax(jack) * 1.1f;  // a gate that goes straight to the jack
    for (int i = 0; i < POINTS; i++) c.y.push_back((i * 4 / POINTS) % 2 ? 0 : 1 / 1.1f);
    return c;
  }
  const OutCfg &o = s_.module(m);
  const ExtraCfg &x = s_.extraOf(m);
  const RhythmCfg &r = s_.rhythmOf(m);
  const float lo = outMin(m), hi = outMax(m), level = s_.ports(m).level, mid = outCentre(m) + o.offset;
  c.lo = lo, c.hi = hi;
  auto part = [&](const char *name, const char *title, float from = 0, float to = 0) {
    const std::string key = "out" + std::to_string(m + 1) + "." + name;
    if (index_.count(key)) c.parts.push_back({key, title, valueName(key), from, to});
  };
  auto draw = [&](auto volts) {  // volts(0..1) for every point
    for (int i = 0; i < POINTS; i++) {
      float v = volts((float)i / (POINTS - 1));
      if (x.output == (uint8_t)JackOut::Inverted) v = swings(o.mode) ? 2 * mid - v : o.mode == OutMode::Envelope ? o.peak * level - v : hi * level - v;
      c.y.push_back(std::min(1.0f, std::max(0.0f, (std::min(hi, std::max(lo, v)) - c.lo) / (c.hi - c.lo))));
    }
  };
  auto pulses = [&](auto high) { draw([&, high](float t) { return high(t) ? hi * level : 0.0f; }); };
  if (x.output == (uint8_t)JackOut::Eor || x.output == (uint8_t)JackOut::Eoc) {  // a gate made out of it
    pulses([](float t) { return std::fmod(t * 3, 1.0f) > 0.5f; });
    return c;
  }

  switch (o.mode) {
    case OutMode::Off: return c;
    case OutMode::Envelope: {
      auto width = [](float s) { return 0.6f + 0.35f * std::log10(std::max(0.001f, s) * 1000); };  // 1 ms: 0.6, 10 s: 2
      const bool loop = s_.ports(m).cycle != 0, bend = s_.curveOf(m) != 0;
      float a = width(o.attack), dc = width(o.decay), su = loop ? 0 : 1, re = width(o.release);
      const float all = a + dc + su + re;
      a /= all, dc /= all, su /= all, re /= all;
      const float top = o.peak * level, hold = top * o.sustain;
      auto to = [&](float from, float end, float t) {  // natural = quick at first, like a string that fades
        return from + (end - from) * (bend ? (1 - std::exp(-5 * t)) / (1 - std::exp(-5.0f)) : t);
      };
      draw([&](float t) {
        if (t < a) return top * t / a;
        if (t < a + dc) return to(top, hold, (t - a) / dc);
        if (t < a + dc + su) return hold;
        return to(hold, 0, (t - a - dc - su) / re);
      });
      part("attack_ms", "Attack", 0, a), part("decay_ms", "Decay", a, a + dc);
      if (!loop) part("sustain", "Sustain", a + dc, a + dc + su);
      part("release_ms", "Release", a + dc + su, 1);
      return c;
    }
    case OutMode::Lfo:
    case OutMode::LfoGated:
      draw([&](float t) { return mid + o.depth * level * wave(o.shape, t * 2); });
      part("shape", "Shape"), part(o.sync ? "div" : "rate", o.sync ? "Length" : "Speed"), part("depth", "Depth"), part("offset", "Offset");
      break;
    case OutMode::SampleHold:
      draw([&](float t) { return outCentre(m) + (o.offset + o.depth * chance((int)(t * 7.99f))) * level; });
      part("gate", "Trigger"), part("depth", "Depth"), part("offset", "Offset");
      break;
    case OutMode::Noise:
      draw([&](float t) { return mid + o.depth * level * chance((int)(t * 1000)); });
      part("noise", "Colour"), part("depth", "Depth"), part("offset", "Offset");
      break;
    case OutMode::Wobble: {  // in cents around the pitch that goes in
      c.lo = -0.05f, c.hi = 0.05f;
      if (o.depth > 0.05f) c.lo = -o.depth, c.hi = o.depth;
      for (int i = 0; i < POINTS; i++) {
        const float t = (float)i / (POINTS - 1), rnd = smooth(t * 5, 1);
        const auto type = (wobble::Type)x.wobble;
        const float v = type == wobble::Type::Vinyl ? 0.7f * std::sin(PI2 * t * 3) + 0.3f * rnd
                        : type == wobble::Type::Tape ? 0.85f * rnd + 0.15f * std::sin(PI2 * t * 23) : rnd;
        c.y.push_back((v * o.depth - c.lo) / (c.hi - c.lo));
      }
      part("wobble", "Type"), part("depth", "Depth"), part("rate", "Speed");
      break;
    }
    case OutMode::Fixed:
      draw([&](float) { return o.fixedV * level; });
      part("fixed", "Voltage", 0, 1);
      return c;
    case OutMode::Quantizer: case OutMode::SeqPitch: case OutMode::MidiPitch: {  // a pitch: stairs
      static const float MELODY[] = {0, 3, 7, 12, 10, 7, 3, 5};
      c.lo = -0.25f, c.hi = 1.25f;
      for (int i = 0; i < POINTS; i++) c.y.push_back((MELODY[i * 8 / POINTS] / 12 - c.lo) / (c.hi - c.lo));
      if (o.mode == OutMode::Quantizer) part("qscale", "Scale");
      if (o.mode == OutMode::MidiPitch) part("gate", "Voice");
      break;
    }
    case OutMode::Euclid: {
      const int n = std::max<int>(1, r.steps);
      pulses([&](float t) {
        const float s = std::min(t, 0.9999f) * (float)n;
        return rhythm::euclid(n, r.hits, r.rotate, (uint32_t)s) && s - std::floor(s) < 0.5f;
      });
      part("steps", "Steps"), part("hits", "Hits"), part("rotate", "Rotate");
      break;
    }
    case OutMode::Drums:
      pulses([&](float t) {
        const float s = std::min(t, 0.9999f) * 16;
        return rhythm::drumHit(r.voice, r.map, r.fill, (uint32_t)s) && s - std::floor(s) < 0.5f;
      });
      part("voice", "Drum"), part("map", "Style"), part("fill", "Busy");
      break;
    case OutMode::Velocity:
      draw([&](float t) { return std::fmod(t * 4, 1.0f) < 0.6f ? hi * level * (0.65f + 0.35f * chance((int)(t * 4) + 2)) : 0.0f; });
      break;
    case OutMode::ModWheel:
      draw([&](float t) { return hi * level * (0.5f - 0.5f * std::cos(PI2 * t)); });
      break;
    case OutMode::Clock:
      pulses([](float t) { return std::fmod(t * 6, 1.0f) < 0.5f; });
      part("div", "Note length");
      break;
    case OutMode::Gate:
      pulses([](float t) { return (t > 0.08f && t < 0.35f) || (t > 0.55f && t < 0.9f); });
      part("gate", "Trigger");
      break;
    default:
      pulses([](float t) { return (t > 0.1f && t < 0.3f) || (t > 0.45f && t < 0.55f) || (t > 0.75f && t < 0.95f); });
      break;
  }
  // the parts are not a piece of the time here: next to each other, all as wide
  for (size_t i = 0; i < c.parts.size(); i++) c.parts[i].from = (float)i / c.parts.size(), c.parts[i].to = (float)(i + 1) / c.parts.size();
  return c;
}

}  // namespace rig
