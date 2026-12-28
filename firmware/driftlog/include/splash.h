// The loading screen, in black and white: a shack at night, lightning strikes it, and it bursts apart into the
// logo (logo.h). Below it the name, and a line that shows how far the start is.
// Only drawing in here, so tools/preview.cpp can make pictures of it on a PC.
//
//   splash::draw(canvas, seconds, 0.6f, "WiFi");   // 60 % started, busy with the WiFi
#pragma once
#include <algorithm>
#include <cmath>

#include "brand.h"
#include "canvas.h"
#include "logo.h"

namespace splash {

constexpr float STRIKE = 0.7f;  // the lightning hits
constexpr float OPEN_S = 2.0f;  // from then on the picture stands still

constexpr uint16_t BLACK = rgb(0, 0, 0), WHITE = rgb(255, 255, 255);

// 0 before `from`, 1 after `to`, and in between it starts quickly and stops softly
inline float ease(float t, float from, float to) {
  const float x = std::max(0.0f, std::min(1.0f, (t - from) / (to - from)));
  return 1 - (1 - x) * (1 - x) * (1 - x);
}

// A line of any thickness with round ends and soft edges: every pixel near it gets its share, depending on
// its distance to the line. `ink` = 0 for black on white, 255 for white on black
inline void stroke(Canvas &c, logo::Pt a, logo::Pt b, float thick, int ink) {
  const float r = thick / 2 + 0.5f, dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
  const int x0 = std::max(0, (int)std::floor(std::min(a.x, b.x) - r)), x1 = std::min(Canvas::W - 1, (int)std::ceil(std::max(a.x, b.x) + r));
  const int y0 = std::max(0, (int)std::floor(std::min(a.y, b.y) - r)), y1 = std::min(Canvas::H - 1, (int)std::ceil(std::max(a.y, b.y) + r));
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) {
      const float px = x - a.x, py = y - a.y;
      const float f = len2 > 0 ? std::max(0.0f, std::min(1.0f, (px * dx + py * dy) / len2)) : 0;
      const float ex = px - f * dx, ey = py - f * dy, d2 = ex * ex + ey * ey;
      if (d2 >= r * r) continue;
      const int cover = (int)(255 * std::min(1.0f, r - std::sqrt(d2)));
      // Where two lines meet the strongest one counts, so a corner doesn't get a blob
      const int now = (c.pixels()[y * Canvas::W + x] >> 5 & 63) * 255 / 63;
      const int v = ink ? std::max(now, cover) : std::min(now, 255 - cover);
      c.pixel(x, y, rgb(v, v, v));
    }
}

// A whole drawing at (x, y), made `scale` times as big
inline void draw(Canvas &c, const logo::Drawing &d, float x, float y, float scale, float thick, int ink) {
  for (const logo::Line &l : d)
    for (size_t i = 1; i < l.size(); i++)
      stroke(c, {x + l[i - 1].x * scale, y + l[i - 1].y * scale}, {x + l[i].x * scale, y + l[i].y * scale}, thick, ink);
}

inline void draw(Canvas &c, float t, float progress, const char *busy) {
  constexpr float SIZE = 1.45f, X = (Canvas::W - 100 * SIZE) / 2, Y = 10, THICK = 4;
  const bool night = t < STRIKE;           // the flash turns night into day, once
  const int ink = night ? 255 : 0;
  const uint16_t fg = night ? WHITE : BLACK;
  c.clear(night ? BLACK : WHITE);

  if (night) {
    draw(c, logo::whole(), X, Y, SIZE, THICK, ink);
    // the lightning comes down from the top in the last moment before it hits
    const logo::Line path = {{61, -8}, {47, 6}, {55, 10}, {50, 24}};
    const float down = 3 * ease(t, STRIKE - 0.15f, STRIKE);
    for (int i = 0; i < 3 && down > i; i++) {
      const float f = std::min(1.0f, down - i);
      const logo::Pt a = path[i], b = path[i + 1];
      draw(c, {{a, {a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f}}}, X, Y, SIZE, THICK, ink);
    }
  } else {
    // the parts fly a little too far and fall back to their place
    const float out = 1.35f * ease(t, STRIKE, STRIKE + 0.35f) - 0.35f * ease(t, STRIKE + 0.35f, STRIKE + 1.0f);
    for (const logo::Part &p : logo::parts()) draw(c, logo::thrown(p, out), X, Y, SIZE, THICK, ink);
    draw(c, {logo::bolt()}, X, Y, SIZE, THICK, ink);
    // splinters: they shoot away from the middle and are gone
    const float gone = ease(t, STRIKE, STRIKE + 0.7f);
    for (int i = 0; i < 12 && gone < 0.97f; i++) {
      const float a = -3.4f + i * 0.33f, from = 50 + 60 * gone, to = from + 14 * (1 - gone), cx = 50, cy = 60;  // not down, over the name
      draw(c, {{{cx + from * std::cos(a), cy + from * std::sin(a)}, {cx + to * std::cos(a), cy + to * std::sin(a)}}}, X, Y, SIZE, THICK, ink);
    }
  }

  // --- the name, and how far we are
  float w;
  const logo::Drawing name = logo::words(BRAND_NAME, w);
  constexpr float TALL = 16;
  draw(c, name, (Canvas::W - w * TALL) / 2, 172, TALL, 1.7f, ink);
  const int bar = 180, x = (Canvas::W - bar) / 2;
  c.fillRect(x, 209, bar, 1, rgb(128, 128, 128));
  c.fillRect(x, 208, (int)(bar * std::max(0.0f, std::min(1.0f, progress))), 3, fg);
  c.text(Canvas::W / 2, 218, busy, fg, Font::Small, Align::Center);
}

}  // namespace splash
