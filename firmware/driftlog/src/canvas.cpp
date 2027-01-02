#include "canvas.h"

#include <cstdlib>

#include "fonts.h"

Canvas::Canvas() {
  try {
    px_.assign((size_t)W * H, col::BG);
  } catch (const std::bad_alloc &) {
    px_.clear();  // ok() is false now; the UI then runs without a screen
  }
}

void Canvas::fillRect(int x, int y, int w, int h, uint16_t c) {
  if (!ok()) return;
  // Clip the rectangle to the screen first, then fill row by row.
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > W) w = W - x;
  if (y + h > H) h = H - y;
  if (w <= 0 || h <= 0) return;
  for (int r = y; r < y + h; r++) {
    uint16_t *p = &px_[r * W + x];
    for (int i = 0; i < w; i++) p[i] = c;
  }
}

void Canvas::rect(int x, int y, int w, int h, uint16_t c) {
  hline(x, y, w, c);
  hline(x, y + h - 1, w, c);
  vline(x, y, h, c);
  vline(x + w - 1, y, h, c);
}

void Canvas::line(int x0, int y0, int x1, int y1, uint16_t c, int thick) {
  // Bresenham: step along the longer axis, keep an error term for the other one.
  // A thick line is the same walk with a small square instead of one pixel.
  const int half = (thick - 1) / 2;
  int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    if (thick > 1) fillRect(x0 - half, y0 - half, thick, thick, c);
    else pixel(x0, y0, c);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

void Canvas::fillCircle(int cx, int cy, int r, uint16_t c) {
  for (int dy = -r; dy <= r; dy++) {
    int dx = 0;
    while ((dx + 1) * (dx + 1) + dy * dy <= r * r) dx++;
    hline(cx - dx, cy + dy, 2 * dx + 1, c);
  }
}

int Canvas::charW(Font f) { return f == Font::Big ? FONT_BIG_W : FONT_SMALL_W; }
int Canvas::charH(Font f) { return f == Font::Big ? FONT_BIG_H : FONT_SMALL_H; }

// Mix two RGB565 colours: a = 0..3 (amount of `fg`).
static uint16_t blend(uint16_t bg, uint16_t fg, int a) {
  if (a <= 0) return bg;
  if (a >= 3) return fg;
  int r = (((fg >> 11) & 31) * a + ((bg >> 11) & 31) * (3 - a)) / 3;
  int g = (((fg >> 5) & 63) * a + ((bg >> 5) & 63) * (3 - a)) / 3;
  int b = ((fg & 31) * a + (bg & 31) * (3 - a)) / 3;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

void Canvas::glyph(int x, int y, char ch, uint16_t c, Font f) {
  if (ch < 32 || ch > 126) ch = '?';
  const int w = charW(f), h = charH(f), bpr = (w + 3) / 4;  // bytes per glyph row
  const uint8_t *g = (f == Font::Big ? FONT_BIG : FONT_SMALL) + (ch - 32) * bpr * h;
  for (int r = 0; r < h; r++) {
    int py = y + r;
    if (py < 0 || py >= H) continue;
    for (int i = 0; i < w; i++) {
      int px = x + i;
      if (px < 0 || px >= W) continue;
      int a = (g[r * bpr + i / 4] >> (6 - 2 * (i % 4))) & 3;  // 2 bits per pixel
      if (a) px_[py * W + px] = blend(px_[py * W + px], c, a);
    }
  }
}

int Canvas::text(int x, int y, const char *s, uint16_t c, Font f, Align a) {
  if (!ok() || !s) return x;
  int w = textW(s, f);
  if (writeDown && *s)
    writeDown->push_back({(int16_t)(a == Align::Center ? x - w / 2 : x), (int16_t)y, c, f == Font::Big, a == Align::Right, s});
  if (a == Align::Center) x -= w / 2;
  if (a == Align::Right) x -= w;
  for (; *s; s++, x += charW(f)) glyph(x, y, *s, c, f);
  return x;
}
