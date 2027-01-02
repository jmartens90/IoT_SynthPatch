// Canvas: a picture in RAM (320 x 240 pixels, RGB565) that the UI draws on.
//
// Why draw in RAM first instead of straight on the display?
//  - Drawing in RAM is fast and never flickers: the display only gets the finished picture.
//  - Only the parts that changed are sent (see St7789::push), so a page with one moving
//    number costs a few ms of SPI time instead of 35 ms for the whole screen.
//  - The same class compiles on a PC (no Arduino code in here), which is how
//    tools/preview.cpp renders the screens to PNG files.
//
// C++ lesson: a plain class that owns a block of memory. The pixels live in a std::vector,
// so the memory is freed automatically when the Canvas is destroyed (RAII). On the ESP the
// vector's memory comes from the PSRAM through a custom allocator (see psram_alloc.h).
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "psram_alloc.h"

// RGB565: 5 bits red, 6 bits green, 5 bits blue packed in 16 bits.
// constexpr = computed by the compiler, so rgb(255, 0, 0) costs nothing at runtime.
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// The colours of the UI, dark or light (Menu > System > Screen). They are variables and not constants, so
// every page keeps writing col::TEXT and gets the colour of now. `inline` = one variable, shared by all files.
namespace col {
struct Palette {
  uint16_t bg, panel, line, text, dim;
  uint16_t accent, edit;  // selected, being changed
  uint16_t good, warn, bad, lfo, env, midi;
  uint16_t ink;  // text on a line that is filled with accent or edit
};
constexpr Palette DARK = {rgb(8, 10, 16),     rgb(24, 28, 40),   rgb(52, 58, 76),    rgb(225, 228, 236), rgb(130, 136, 152),
                          rgb(255, 170, 40),  rgb(60, 170, 255), rgb(60, 220, 110),  rgb(255, 200, 60),  rgb(255, 80, 70),
                          rgb(90, 200, 255),  rgb(255, 140, 210), rgb(170, 140, 255), 0};
// The paper, ink and cable red of the web page. The other colours are dark, so you can read them on paper
constexpr Palette LIGHT = {rgb(244, 241, 234), rgb(228, 223, 211), rgb(190, 182, 166), rgb(23, 21, 15),  rgb(96, 90, 80),
                           rgb(178, 48, 36),   rgb(40, 84, 140),   rgb(36, 112, 48),   rgb(140, 88, 0),  rgb(192, 40, 28),
                           rgb(24, 100, 134),  rgb(150, 48, 104),  rgb(94, 66, 160),   0xFFFF};
inline uint16_t BG = DARK.bg, PANEL = DARK.panel, LINE = DARK.line, TEXT = DARK.text, DIM = DARK.dim, ACCENT = DARK.accent,
                EDIT = DARK.edit, GOOD = DARK.good, WARN = DARK.warn, BAD = DARK.bad, LFO = DARK.lfo, ENV = DARK.env,
                MIDI = DARK.midi, INK = DARK.ink;
inline void use(bool light) {
  const Palette &p = light ? LIGHT : DARK;
  BG = p.bg, PANEL = p.panel, LINE = p.line, TEXT = p.text, DIM = p.dim, ACCENT = p.accent, EDIT = p.edit;
  GOOD = p.good, WARN = p.warn, BAD = p.bad, LFO = p.lfo, ENV = p.env, MIDI = p.midi, INK = p.ink;
}
}  // namespace col

enum class Font : uint8_t { Small, Big };  // 8x16 and 19x36 pixels per character
enum class Align : uint8_t { Left, Center, Right };

class Canvas {
 public:
  static constexpr int W = 320, H = 240;

  Canvas();
  bool ok() const { return px_.size() == (size_t)W * H; }  // false if there was no memory

  void clear(uint16_t c) { fillRect(0, 0, W, H, c); }
  void fillRect(int x, int y, int w, int h, uint16_t c);
  void rect(int x, int y, int w, int h, uint16_t c);  // outline
  void hline(int x, int y, int w, uint16_t c) { fillRect(x, y, w, 1, c); }
  void vline(int x, int y, int h, uint16_t c) { fillRect(x, y, 1, h, c); }
  void line(int x0, int y0, int x1, int y1, uint16_t c, int thick = 1);  // any angle (Bresenham), thick in pixels
  void fillCircle(int cx, int cy, int r, uint16_t c);
  void pixel(int x, int y, uint16_t c) {
    if (x >= 0 && y >= 0 && x < W && y < H) px_[y * W + x] = c;
  }

  // Text with anti-aliased edges, blended onto whatever is already there.
  // Returns the x just after the text.
  int text(int x, int y, const char *s, uint16_t c, Font f = Font::Small, Align a = Align::Left);
  int text(int x, int y, const std::string &s, uint16_t c, Font f = Font::Small, Align a = Align::Left) {
    return text(x, y, s.c_str(), c, f, a);
  }
  // v3.52: while this is set, every text is also written down here, so that the phone app can show the
  // same page (toolview.h)
  struct Written {
    int16_t x, y;  // of the left end, or of the right end for Align::Right
    uint16_t colour;
    bool big, right;
    std::string text;
  };
  std::vector<Written> *writeDown = nullptr;
  static int charW(Font f);
  static int charH(Font f);
  static int textW(const char *s, Font f) { return charW(f) * (int)strlen_(s); }

  const uint16_t *pixels() const { return px_.data(); }

 private:
  static size_t strlen_(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
  }
  void glyph(int x, int y, char ch, uint16_t c, Font f);
  std::vector<uint16_t, PsramAllocator<uint16_t>> px_;
};
