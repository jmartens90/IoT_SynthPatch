// PsramAllocator: tells a std::vector to take its memory from the PSRAM.
//
// The screen picture is 320 * 240 * 2 = 150 KB. The ESP32-S3's internal RAM is ~320 KB and WiFi
// needs a good part of it, so the picture goes into the 2 MB PSRAM of the N16R2 module.
// If there is no PSRAM (or it is not enabled), it falls back to normal RAM.
//
// C++ lesson: a TEMPLATE. `PsramAllocator<T>` is a recipe the compiler fills in for any type T.
// std::vector<uint16_t, PsramAllocator<uint16_t>> uses it instead of the default allocator.
// The standard library only needs allocate(), deallocate() and value_type from it.
#pragma once
#include <cstdlib>
#include <new>

#ifdef ARDUINO
#include <esp_heap_caps.h>
#endif

template <typename T>
struct PsramAllocator {
  using value_type = T;
  PsramAllocator() = default;
  template <typename U>
  PsramAllocator(const PsramAllocator<U> &) {}  // needed by the standard library, does nothing

  T *allocate(std::size_t n) {
    void *p = nullptr;
#ifdef ARDUINO
    p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_8BIT);  // no PSRAM: internal RAM
#else
    p = std::malloc(n * sizeof(T));
#endif
    if (!p) throw std::bad_alloc();
    return static_cast<T *>(p);
  }
  void deallocate(T *p, std::size_t) { std::free(p); }  // heap_caps memory is freed with free() too
};
template <typename A, typename B>
bool operator==(const PsramAllocator<A> &, const PsramAllocator<B> &) { return true; }
template <typename A, typename B>
bool operator!=(const PsramAllocator<A> &, const PsramAllocator<B> &) { return false; }

// v3.28.1: one big object of type T in the PSRAM, made at the first use and never freed. A normal
// "static T x;" always takes internal RAM, and WiFi stops answering when that runs out. Use it inside
// a function, so it is made after the PSRAM was started:
//   static T &x() { static T &t = inPsram<T>(); return t; }
template <typename T>
T &inPsram() {
  return *new (PsramAllocator<T>().allocate(1)) T();
}
