// ST7789 driver for the DFR0664 2.0" 240x320 IPS screen on J18, used in landscape (320 x 240).
//
// Written here instead of using a library so you can see what a display driver really does:
//  1. a short list of commands at start-up (wake up, colour format, orientation, display on)
//  2. for every update: "column range", "row range", "memory write", then the pixel bytes.
// The UI draws into a Canvas (RAM); push() compares the Canvas with what was sent last time
// in strips of 8 rows and only sends the strips that changed.
#pragma once
#include <Arduino.h>

#include "canvas.h"

class St7789 {
 public:
  bool begin(bool flip);          // flip = rotate 180 degrees
  void setFlip(bool flip);
  void push(const Canvas &c, bool all = false);  // send the changed parts (or everything)
  void backlight(uint8_t level);  // 0 = off .. 255 = full
  void sleep(bool on);            // display controller sleep (backlight separately)
  void fill(uint16_t colour);     // whole screen one colour, straight to the display (wiring test)
  uint32_t strips() const { return strips_; }  // strips sent since boot (diagnostics)
  bool started() const { return started_; }

 private:
  void cmd(uint8_t c);
  void data(const uint8_t *d, size_t n);
  void cmd(uint8_t c, std::initializer_list<uint8_t> d);  // command + parameter bytes
  void window(int x, int y, int w, int h);

  static constexpr int STRIP = 8;  // rows per strip
  static constexpr int NSTRIPS = Canvas::H / STRIP;
  uint32_t sent_[NSTRIPS] = {};    // hash of every strip as it was last sent
  bool started_ = false;
  uint32_t strips_ = 0;
};
