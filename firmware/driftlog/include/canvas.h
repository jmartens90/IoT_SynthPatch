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

namespace col {  // the colour palette of the UI
constexpr uint16_t BG = rgb(8, 10, 16);
constexpr uint16_t PANEL = rgb(24, 28, 40);
constexpr uint16_t LINE = rgb(52, 58, 76);
constexpr uint16_t TEXT = rgb(225, 228, 236);
constexpr uint16_t DIM = rgb(130, 136, 152);
constexpr uint16_t ACCENT = rgb(255, 170, 40);  // selection
constexpr uint16_t EDIT = rgb(60, 170, 255);    // value being changed
constexpr uint16_t GOOD = rgb(60, 220, 110);
constexpr uint16_t WARN = rgb(255, 200, 60);
constexpr uint16_t BAD = rgb(255, 80, 70);
constexpr uint16_t LFO = rgb(90, 200, 255);
constexpr uint16_t ENV = rgb(255, 140, 210);
constexpr uint16_t MIDI = rgb(170, 140, 255);
constexpr uint16_t BLACK = 0;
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
  void line(int x0, int y0, int x1, int y1, uint16_t c);  // any angle (Bresenham)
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
