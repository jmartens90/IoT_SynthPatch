#pragma once
// HOT in front of a function: keep it in the ESP32's internal RAM instead of in flash. The flash is slow, and the
// 16 KB cache in front of it is shared by everything on both cores, so what runs a thousand times a second gets
// thrown out of it again and again. That RAM is scarce (the heap uses the same memory): only for small functions
// that run all the time. On the PC it means nothing.
// HOT only works for a function in a .cpp file. A function of a class in a header gets HOT_PART: it becomes part of
// the HOT function that calls it.
#ifdef ESP_PLATFORM
#include <esp_attr.h>
#define HOT IRAM_ATTR
#define HOT_PART inline __attribute__((always_inline))
#else
#define HOT
#define HOT_PART inline
#endif
