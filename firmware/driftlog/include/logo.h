// The logo: a shack that is blown apart by a lightning strike, and the name in capitals. Everything is made
// of lines of one thickness with round ends, so it can be drawn on the module's screen (splash.h) and be
// written as an SVG path for the web pages and the phone app (tools/make_logo.cpp -> include/logo_svg.h).
// Only sums in here, no Arduino code.
#pragma once
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace logo {

struct Pt {
  float x, y;
};
using Line = std::vector<Pt>;     // points with a line from each one to the next
using Drawing = std::vector<Line>;

// ---------------------------------------------------------------- the shack, in a square of 100 x 100
// A part of the shack, and where the explosion throws it: moved by (dx, dy), turned by `turn` degrees
struct Part {
  Drawing lines;
  float dx, dy, turn;
};

inline Line box(float x, float y, float w, float h) { return {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, {x, y}}; }

// Before the strike: the whole shack
inline Drawing whole() {
  return {{{14, 52}, {50, 24}, {86, 52}, {14, 52}},              // roof
          {{23, 52}, {23, 90}, {77, 90}, {77, 52}},              // walls
          box(31, 62, 12, 12),                                   // window
          {{57, 90}, {57, 64}, {69, 64}, {69, 90}}};             // door
}

// After it: the same shack, torn along the lightning
inline std::vector<Part> parts() {
  return {
      {{{{14, 52}, {47, 26}, {38, 52}, {14, 52}}}, -9, -6, -13},                                     // roof, left
      {{{{86, 52}, {55, 27}, {61, 52}, {86, 52}}}, 12, -6, 13},                 // roof, right
      {{{{23, 57}, {42, 57}, {37, 90}, {23, 90}, {23, 57}}, box(28.3f, 63.5f, 7.4f, 7.4f)}, -8, 1, -8},          // wall with the window
      {{{{77, 57}, {60, 57}, {50, 90}, {77, 90}, {77, 57}}, {{62, 90}, {62, 70}, {71, 70}, {71, 90}}}, 9, 1, 8},  // with the door
      {{{{30, 36}, {38, 29}}}, -12, -17, -25},                                                       // two planks of the roof
      {{{{66, 32}, {74, 38}}}, 19, -18, 30},
  };
}

inline Line bolt() { return {{58, 1}, {39, 47}, {50, 47}, {42, 95}, {66, 37}, {55, 37}, {69, 1}, {58, 1}}; }

// Moves a part along with the explosion: out = 0 in its place, 1 = as far as it goes
inline Drawing thrown(const Part &p, float out) {
  float cx = 0, cy = 0;
  const Line &edge = p.lines[0];
  for (const Pt &q : edge) cx += q.x / edge.size(), cy += q.y / edge.size();
  const float a = p.turn * out * 3.14159265f / 180, s = std::sin(a), c = std::cos(a);
  Drawing d = p.lines;
  for (Line &l : d)
    for (Pt &q : l) {
      const float x = q.x - cx, y = q.y - cy;
      q = {cx + x * c - y * s + p.dx * out, cy + x * s + y * c + p.dy * out};
    }
  return d;
}

// The logo itself: everything at its place after the strike
inline Drawing shack() {
  Drawing d;
  for (const Part &p : parts())
    for (Line &l : thrown(p, 1)) d.push_back(std::move(l));
  d.push_back(bolt());
  return d;
}

// ---------------------------------------------------------------- the letters: 1 high, y goes down
// A piece of an ellipse, from angle a to angle b in degrees (0 = right, 90 = down)
inline void arc(Line &l, float cx, float cy, float rx, float ry, float a, float b) {
  const int n = std::max(4, (int)(std::fabs(b - a) / 20));
  for (int i = 0; i <= n; i++) {
    const float r = (a + (b - a) * i / n) * 3.14159265f / 180;
    l.push_back({cx + rx * std::cos(r), cy + ry * std::sin(r)});
  }
}

// Only the letters of our own name (tools/test_logo.cpp checks that none is missing). Returns the width
inline float letter(char ch, Drawing &d) {
  Line l;
  switch (ch) {
    case 'T': d = {{{0, 0}, {.68f, 0}}, {{.34f, 0}, {.34f, 1}}}; return .68f;
    case 'H': d = {{{0, 0}, {0, 1}}, {{.72f, 0}, {.72f, 1}}, {{0, .48f}, {.72f, .48f}}}; return .72f;
    case 'E': d = {{{.52f, 0}, {0, 0}, {0, 1}, {.52f, 1}}, {{0, .48f}, {.46f, .48f}}}; return .52f;
    case 'L': d = {{{0, 0}, {0, 1}, {.48f, 1}}}; return .48f;
    case 'V': d = {{{0, 0}, {.4f, 1}, {.8f, 0}}}; return .8f;
    case 'A': d = {{{0, 1}, {.4f, 0}, {.8f, 1}}, {{.14f, .66f}, {.66f, .66f}}}; return .8f;
    case 'K': d = {{{0, 0}, {0, 1}}, {{.64f, 0}, {0, .62f}}, {{.24f, .4f}, {.68f, 1}}}; return .68f;
    case 'O': arc(l, .5f, .5f, .5f, .5f, 0, 360); d = {l}; return 1;
    case 'C': arc(l, .5f, .5f, .5f, .5f, -45, -315); d = {l}; return .86f;
    case 'G': arc(l, .5f, .5f, .5f, .5f, -45, -355); l.push_back({.6f, .54f}); d = {l}; return 1;
    case 'D':
      l = {{0, 1}, {0, 0}};
      arc(l, .28f, .5f, .5f, .5f, -90, 90);
      l.push_back({0, 1});
      d = {l};
      return .78f;
    case 'S':
      arc(l, .29f, .245f, .25f, .245f, -30, -270);
      arc(l, .29f, .745f, .29f, .255f, -90, 145);
      d = {l};
      return .58f;
  }
  d.clear();
  return 0;
}

// A whole text, small letters become capitals. `width` = how wide it is
inline Drawing words(const char *text, float &width) {
  constexpr float GAP = .3f, SPACE = .42f;
  Drawing all;
  float x = 0;
  for (const char *p = text; *p; p++) {
    if (*p == ' ') {
      x += SPACE;
      continue;
    }
    Drawing d;
    const float w = letter(*p >= 'a' && *p <= 'z' ? *p - 32 : *p, d);
    for (Line &l : d) {
      for (Pt &q : l) q.x += x;
      all.push_back(std::move(l));
    }
    x += w + GAP;
  }
  width = x > 0 ? x - GAP : 0;
  return all;
}

}  // namespace logo
