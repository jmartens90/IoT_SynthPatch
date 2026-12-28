// The loading screen: an old wooden shack in the dark. The power comes on: the lamp and the window flicker and
// stay lit, and patch cables creep out of the door, past the toolbox, while the module starts.
// Only drawing in here, so tools/preview.cpp can make pictures of it on a PC.
//
//   splash::draw(canvas, seconds, 0.6f, "WiFi");   // 60 % started, busy with the WiFi
#pragma once
#include <algorithm>
#include <cmath>

#include "brand.h"
#include "canvas.h"

namespace splash {

constexpr float OPEN_S = 2.4f;  // from then on the picture stands still

constexpr uint16_t PAPER = rgb(20, 19, 17), INK = rgb(241, 237, 228), DIM = rgb(154, 148, 138), LINE = rgb(56, 52, 46);
constexpr uint16_t WOOD = rgb(92, 72, 54), WOOD_DARK = rgb(58, 45, 35), WOOD_LIGHT = rgb(122, 97, 73), ROOF = rgb(112, 50, 38), ROOF_DARK = rgb(74, 34, 28);
constexpr uint16_t LIGHT = rgb(244, 214, 140), UNLIT = rgb(34, 31, 28), GROUND = rgb(36, 33, 29), RUST = rgb(150, 66, 44), RUST_LIGHT = rgb(186, 96, 66);
constexpr uint16_t STEEL = rgb(176, 176, 170), STEEL_DARK = rgb(112, 112, 108), CABLE_A = rgb(224, 83, 63), CABLE_B = rgb(90, 143, 214);

// 0 before `from`, 1 after `to`, and in between it starts quickly and stops softly
inline float ease(float t, float from, float to) {
  const float x = std::max(0.0f, std::min(1.0f, (t - from) / (to - from)));
  return 1 - (1 - x) * (1 - x) * (1 - x);
}

// A line of `r` pixels to each side, with round ends
inline void thick(Canvas &c, float x0, float y0, float x1, float y1, int r, uint16_t colour) {
  const int n = std::max(1, (int)(std::hypot(x1 - x0, y1 - y0) / 1.5f));
  for (int i = 0; i <= n; i++) c.fillCircle((int)std::lround(x0 + (x1 - x0) * i / n), (int)std::lround(y0 + (y1 - y0) * i / n), r, colour);
}

// A patch cable that creeps over the ground from (x, y), in slow waves, with a jack plug at its end.
// `reach` = how far (minus = to the left), `out` = how much of it is out, 0..1
inline void cable(Canvas &c, float x, float y, float reach, float drop, float out, uint16_t colour) {
  if (out <= 0) return;
  float ex = x, ey = y;
  for (float t = 0; t <= out; t += 0.02f) {
    const float nx = x + reach * t, ny = y + drop * std::min(1.0f, t * 4) + 3 * std::sin(t * 14) * t;
    thick(c, ex, ey, nx, ny, 1, colour);
    ex = nx, ey = ny;
  }
  const int d = reach < 0 ? -1 : 1, px = (int)ex, py = (int)ey;
  c.fillRect(d > 0 ? px : px - 12, py - 3, 12, 7, colour);
  c.fillRect(d > 0 ? px + 12 : px - 21, py - 1, 9, 3, STEEL);
}

// A lamp on old wiring: a few flashes, then it stays on
inline bool lit(float t, float from) {
  const float x = t - from;
  return x > 0.55f || (x > 0 && x < 0.07f) || (x > 0.2f && x < 0.3f) || (x > 0.38f && x < 0.44f);
}

inline void draw(Canvas &c, float t, float progress, const char *busy) {
  c.clear(PAPER);
  const int L = 102, R = 214, TOP = 66, BOT = 138;  // the walls
  const bool window = lit(t, 0.4f), lamp = lit(t, 0.7f), door = t > 1.2f;
  c.fillRect(40, BOT, 240, 2, GROUND);

  // --- the pole with the power line, and a spark on it when the power comes on
  c.fillRect(48, 26, 4, BOT - 26, WOOD_DARK);
  c.fillRect(38, 32, 24, 3, WOOD_DARK);
  for (int i = 0; i <= 60; i++) {  // the wire hangs through a little
    const int x = 58 + i, y = 32 + i * 14 / 60 + (int)(10 * std::sin(i * 3.1416f / 60));
    c.pixel(x, y, STEEL_DARK);
    c.pixel(x, y + 1, STEEL_DARK);
  }
  if (t > 0.05f && t < 0.45f) {
    const int i = (int)(60 * (t - 0.05f) / 0.4f), x = 58 + i, y = 32 + i * 14 / 60 + (int)(10 * std::sin(i * 3.1416f / 60));
    c.line(x - 5, y - 6, x + 1, y, LIGHT), c.line(x + 1, y, x - 2, y + 2, LIGHT), c.line(x - 2, y + 2, x + 5, y + 8, LIGHT);
    c.fillCircle(x, y, 2, LIGHT);
  }

  // --- the walls: planks, and no two the same
  for (int x = L; x < R; x += 8) {
    const int n = (x - L) / 8;
    c.fillRect(x, TOP, 7, BOT - TOP - (n * 5) % 3, n * 7 % 5 == 1 ? WOOD_LIGHT : n % 3 ? WOOD : rgb(82, 64, 48));
    c.vline(x + 7, TOP, BOT - TOP, WOOD_DARK);
    c.fillRect(x + 3, TOP + 10 + (n * 29) % 50, 1, 5, WOOD_DARK);
  }
  // --- the roof, a bit crooked, with a patch on it and a chimney
  c.fillRect(186, 30, 12, 24, WOOD_DARK);
  c.fillRect(184, 28, 16, 4, STEEL_DARK);
  for (int i = 0; i < 30; i++) {
    const float f = i / 29.0f;
    const int x0 = (int)(136 - 46 * f), x1 = (int)(178 + 48 * f), y = 38 + i;
    c.fillRect(x0, y, x1 - x0, 1, i % 8 == 7 ? ROOF_DARK : ROOF);
    c.fillRect(x0, y + (i > 26 ? 2 : 0), 3, 1, ROOF_DARK);
  }
  c.fillRect(92, 68, 134, 3, ROOF_DARK);
  c.fillRect(120, 50, 16, 11, STEEL_DARK), c.rect(120, 50, 16, 11, ROOF_DARK);

  // --- the window
  c.fillRect(110, 84, 30, 24, WOOD_DARK);
  c.fillRect(112, 86, 26, 20, window ? LIGHT : UNLIT);
  c.vline(124, 86, 20, WOOD_DARK), c.vline(125, 86, 20, WOOD_DARK), c.fillRect(112, 95, 26, 2, WOOD_DARK);
  c.fillRect(107, 108, 36, 3, WOOD_LIGHT);

  // --- the door: shut, then open with the light behind it
  c.fillRect(156, 86, 30, BOT - 86, WOOD_DARK);
  if (door) {
    const int open = (int)(26 * ease(t, 1.2f, 1.7f));
    c.fillRect(158, 88, 26, BOT - 88, WOOD);
    c.fillRect(158, 88, open, BOT - 88, LIGHT);
    for (int i = 0; i < 9 && open > 20; i++)  // the light falls on the ground
      c.fillRect(158 - i, BOT + 2 + i, 26 + 2 * i, 1, rgb(110 - i * 9, 96 - i * 8, 66 - i * 5));
  } else {
    c.fillRect(158, 88, 26, BOT - 88, WOOD);
    c.vline(166, 88, BOT - 88, WOOD_DARK), c.vline(175, 88, BOT - 88, WOOD_DARK);
    c.fillRect(179, 112, 3, 3, STEEL);
  }
  // --- the sign above it: high voltage
  c.fillRect(193, 86, 16, 18, lamp ? LIGHT : STEEL_DARK);
  c.line(203, 88, 198, 95, PAPER), c.line(204, 88, 199, 95, PAPER), c.line(198, 95, 204, 95, PAPER);
  c.line(204, 95, 199, 102, PAPER), c.line(203, 95, 198, 102, PAPER);
  c.fillRect(168, 76, 6, 3, STEEL_DARK), c.fillCircle(171, 81, 3, lamp ? LIGHT : UNLIT);

  // --- the toolbox at the door, and what comes out of the shack
  cable(c, 164, BOT - 1, -96, 7, ease(t, 1.5f, 2.4f), CABLE_B);
  cable(c, 176, BOT - 1, 88, 9, ease(t, 1.7f, 2.4f), CABLE_A);
  c.fillRect(229, 124, 30, 14, RUST), c.fillRect(229, 124, 30, 3, RUST_LIGHT), c.fillRect(241, 125, 6, 5, STEEL);
  c.fillRect(237, 118, 14, 2, STEEL_DARK), c.fillRect(237, 118, 2, 6, STEEL_DARK), c.fillRect(249, 118, 2, 6, STEEL_DARK);

  // --- the name, and how far we are
  c.text(Canvas::W / 2, 157, BRAND_FIRST, DIM, Font::Small, Align::Center);
  c.text(Canvas::W / 2, 172, BRAND_REST, INK, Font::Big, Align::Center);
  const int bar = 180, x = (Canvas::W - bar) / 2;
  c.fillRect(x, 216, bar, 2, LINE);
  c.fillRect(x, 216, (int)(bar * std::max(0.0f, std::min(1.0f, progress))), 2, CABLE_A);
  c.text(Canvas::W / 2, 221, busy, DIM, Font::Small, Align::Center);
}

}  // namespace splash
