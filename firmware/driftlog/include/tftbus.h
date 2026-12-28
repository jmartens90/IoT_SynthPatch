// The display SPI bus (IO12 SCLK, IO11 MOSI, IO9 MISO) is shared by the ST7789 screen (CS IO10)
// and the micro-SD slot on the same DFR0664 module (CS IO7).
// The screen is drawn by the UI task and the log is written to SD by the control task, so
// both take this lock first. Use it as  `tftbus::Lock lk;`  - it unlocks itself at the end
// of the block (RAII), so an early return can never leave the bus locked.
#pragma once
#include <Arduino.h>
#include <SPI.h>

namespace tftbus {

SPIClass &spi();  // begun on first use
void lock();
void unlock();

struct Lock {
  Lock() { lock(); }
  ~Lock() { unlock(); }
  Lock(const Lock &) = delete;             // a lock must not be copied
  Lock &operator=(const Lock &) = delete;
};

}  // namespace tftbus
