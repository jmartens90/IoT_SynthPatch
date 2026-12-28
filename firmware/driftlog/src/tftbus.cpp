#include "tftbus.h"

#include "pins.h"

namespace tftbus {

static SPIClass bus(FSPI);
static SemaphoreHandle_t mtx = nullptr;

static void init() {
  if (mtx) return;
  mtx = xSemaphoreCreateRecursiveMutex();  // recursive: the same task may lock twice
  for (int cs : {PIN_TFT_CS, PIN_SD_CS}) {  // both chips deselected before the bus starts
    pinMode(cs, OUTPUT);
    digitalWrite(cs, HIGH);
  }
  bus.begin(PIN_TFT_SCLK, PIN_TFT_MISO, PIN_TFT_MOSI, -1);
}

SPIClass &spi() {
  init();
  return bus;
}
void lock() {
  init();
  xSemaphoreTakeRecursive(mtx, portMAX_DELAY);
}
void unlock() { xSemaphoreGiveRecursive(mtx); }

}  // namespace tftbus
