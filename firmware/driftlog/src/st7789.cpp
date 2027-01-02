#include "st7789.h"

#include <array>

#include "psram_alloc.h"

#include "pins.h"
#include "tftbus.h"

// 20 MHz: the chip could do more, but the clock goes through the J18 header and the module's wires.
// A full screen takes ~80 ms at this speed; normally only a few strips change per frame.
static constexpr uint32_t SPI_HZ = 20000000;
static constexpr uint32_t INIT_HZ = 4000000;  // start-up commands slower still
static constexpr int BL_CH = 4;                // LEDC PWM channel for the backlight

void St7789::cmd(uint8_t c) {
  digitalWrite(PIN_TFT_DC, LOW);  // DC low = command byte
  tftbus::spi().write(c);
  digitalWrite(PIN_TFT_DC, HIGH);  // DC high = data bytes follow
}

void St7789::data(const uint8_t *d, size_t n) { tftbus::spi().writeBytes(d, n); }

void St7789::cmd(uint8_t c, std::initializer_list<uint8_t> d) {
  cmd(c);
  for (uint8_t b : d) tftbus::spi().write(b);
}

// The caller holds the bus and CS low.
void St7789::window(int x, int y, int w, int h) {
  int x1 = x + w - 1, y1 = y + h - 1;
  cmd(0x2A, {(uint8_t)(x >> 8), (uint8_t)x, (uint8_t)(x1 >> 8), (uint8_t)x1});  // CASET columns
  cmd(0x2B, {(uint8_t)(y >> 8), (uint8_t)y, (uint8_t)(y1 >> 8), (uint8_t)y1});  // RASET rows
  cmd(0x2C);                                                                    // RAMWR
}

bool St7789::begin(bool flip) {
  pinMode(PIN_TFT_DC, OUTPUT);
  pinMode(PIN_TFT_RST, OUTPUT);
  ledcSetup(BL_CH, 5000, 8);
  ledcAttachPin(PIN_TFT_BLK, BL_CH);
  backlight(0);  // dark until the first picture is on the glass

  digitalWrite(PIN_TFT_RST, HIGH);  // hardware reset pulse
  delay(5);
  digitalWrite(PIN_TFT_RST, LOW);
  delay(20);
  digitalWrite(PIN_TFT_RST, HIGH);
  delay(150);

  // Start-up sequence, the same steps as the Adafruit library maintest used. Every command gets
  // its own CS low..high frame, and the waits from the datasheet are kept.
  auto send = [this](uint8_t c, std::initializer_list<uint8_t> d, int waitMs) {
    {
      tftbus::Lock lk;
      tftbus::spi().beginTransaction(SPISettings(INIT_HZ, MSBFIRST, SPI_MODE0));
      digitalWrite(PIN_TFT_CS, LOW);
      cmd(c, d);
      digitalWrite(PIN_TFT_CS, HIGH);
      tftbus::spi().endTransaction();
    }
    if (waitMs) delay(waitMs);
  };
  send(0x01, {}, 150);                                // SWRESET
  send(0x11, {}, 120);                                // SLPOUT: leave sleep
  send(0x3A, {0x55}, 10);                             // COLMOD: 16 bits per pixel (RGB565)
  send(0x36, {(uint8_t)(flip ? 0xA0 : 0x60)}, 0);     // MADCTL: landscape (or 180 deg turned)
  send(0x2A, {0, 0, 0x01, 0x3F}, 0);                  // CASET 0..319
  send(0x2B, {0, 0, 0, 0xEF}, 0);                     // RASET 0..239
  send(0x21, {}, 10);                                 // INVON: this IPS panel needs inverted colours
  send(0x13, {}, 10);                                 // NORON: normal display mode
  send(0x29, {}, 10);                                 // DISPON
  started_ = true;
  for (auto &h : sent_) h = 0;
  return true;
}

void St7789::setFlip(bool flip) {
  if (!started_) return;
  tftbus::Lock lk;
  tftbus::spi().beginTransaction(SPISettings(SPI_HZ, MSBFIRST, SPI_MODE0));
  digitalWrite(PIN_TFT_CS, LOW);
  cmd(0x36, {(uint8_t)(flip ? 0xA0 : 0x60)});
  digitalWrite(PIN_TFT_CS, HIGH);
  tftbus::spi().endTransaction();
  for (auto &h : sent_) h = 0;  // everything must be sent again
}

void St7789::push(const Canvas &c, bool all) {
  if (!started_ || !c.ok()) return;
  using Strip = std::array<uint8_t, Canvas::W * STRIP * 2>;
  static Strip &strip = inPsram<Strip>();  // one strip, in the byte order the ST7789 wants (v3.60.2 in the PSRAM)
  uint8_t *const buf = strip.data();
  for (int s = 0; s < NSTRIPS; s++) {
    const uint16_t *p = c.pixels() + s * STRIP * Canvas::W;
    // FNV-1a hash of the strip: if it is the same as last time, the strip didn't change.
    uint32_t h = 2166136261u;
    for (int i = 0; i < Canvas::W * STRIP; i++) h = (h ^ p[i]) * 16777619u;
    if (!all && h == sent_[s]) continue;
    sent_[s] = h;
    for (int i = 0; i < Canvas::W * STRIP; i++) {  // RGB565 goes out high byte first
      buf[2 * i] = p[i] >> 8;
      buf[2 * i + 1] = p[i] & 0xFF;
    }
    // Lock per strip, so an SD write never has to wait for a whole screen.
    tftbus::Lock lk;
    tftbus::spi().beginTransaction(SPISettings(SPI_HZ, MSBFIRST, SPI_MODE0));
    digitalWrite(PIN_TFT_CS, LOW);
    window(0, s * STRIP, Canvas::W, STRIP);
    data(buf, strip.size());
    digitalWrite(PIN_TFT_CS, HIGH);
    tftbus::spi().endTransaction();
    strips_++;
  }
}

void St7789::fill(uint16_t colour) {
  if (!started_) return;
  static uint8_t buf[Canvas::W * 2];  // one row
  for (int i = 0; i < Canvas::W; i++) {
    buf[2 * i] = colour >> 8;
    buf[2 * i + 1] = colour & 0xFF;
  }
  tftbus::Lock lk;
  tftbus::spi().beginTransaction(SPISettings(SPI_HZ, MSBFIRST, SPI_MODE0));
  digitalWrite(PIN_TFT_CS, LOW);
  window(0, 0, Canvas::W, Canvas::H);
  for (int y = 0; y < Canvas::H; y++) data(buf, sizeof(buf));
  digitalWrite(PIN_TFT_CS, HIGH);
  tftbus::spi().endTransaction();
  for (auto &h : sent_) h = 0;  // the next push() sends everything again
}

void St7789::backlight(uint8_t level) { ledcWrite(BL_CH, level); }

void St7789::sleep(bool on) {
  if (!started_) return;
  {  // the braces end the lock before the wait below, so SD writes aren't held up
    tftbus::Lock lk;
    tftbus::spi().beginTransaction(SPISettings(SPI_HZ, MSBFIRST, SPI_MODE0));
    digitalWrite(PIN_TFT_CS, LOW);
    cmd(on ? 0x10 : 0x11);  // SLPIN / SLPOUT
    digitalWrite(PIN_TFT_CS, HIGH);
    tftbus::spi().endTransaction();
  }
  delay(on ? 5 : 120);  // the datasheet wants 120 ms after SLPOUT before the next command
}
