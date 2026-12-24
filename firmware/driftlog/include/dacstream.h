// dacstream.h - the signals of the DAC bus as a list of bytes (v3.24). Pure C++, tested on a PC
// with tools/test_dacstream.cpp.
//
// Why: until v3.23 the processor wrote every audio sample itself, over the wires (clock + data)
// that the 8 CV outputs also use. When many triggers came, the CV outputs jumped, their writes
// kept the wires busy, and samples came late or were lost: crackle.
//
// Now, while a V/oct jack is set to Samples, hardware does the timing. The LCD port of the
// ESP32-S3 can send bytes from memory to 8 pins at a fixed speed, fetched by DMA (memory access
// without the processor). We use 5 of those pins as the bus, so every byte is one moment in time:
//
//   bit 0 = clock, bit 1 = data, bit 2 = select V/oct DAC, bit 3 = select CV DAC 1, bit 4 = CV DAC 2
//
// One slot = 200 bytes at 4 MHz = 50 us = one audio sample (20 kHz):
//
//   gap | 24 bits: V/oct DAC A | gap | 24 bits: V/oct DAC B | gap | 16 bits: one CV channel
//   | gap | 16 bits: the CV jack that plays samples (v3.39) | rest
//
// A bit takes 2 bytes: clock high with the new data, then clock low (these DACs read the data
// when the clock falls: SPI mode 1). The clock looks the same in every slot, also when no CV has
// to change, so what leaks from it into the audio is always the same and can't be heard.
#pragma once
#include <stdint.h>

namespace dacstream {

constexpr uint8_t CLK = 1, DATA = 2, SEL_VOCT = 4, SEL_CV1 = 8, SEL_CV2 = 16;
constexpr uint8_t IDLE = SEL_VOCT | SEL_CV1 | SEL_CV2;  // select lines are active LOW: nothing selected
constexpr int SLOT_WORDS = 50, SLOT_BYTES = SLOT_WORDS * 4;
constexpr uint32_t BYTE_RATE = 4000000, SLOT_RATE = BYTE_RATE / SLOT_BYTES;
static_assert(SLOT_RATE == 20000, "one slot = one audio sample");

constexpr uint32_t rep(uint8_t b) { return b * 0x01010101u; }  // the same byte 4 times

// 4 bits of data = 16 bytes / 2 = 2 words. Bytes go out lowest first.
constexpr uint32_t twoBits(int b) {  // b = 0..3, its high bit goes first
  return (CLK | (b & 2 ? DATA : 0)) | (uint32_t)(b & 2 ? DATA : 0) << 8 | (uint32_t)(CLK | (b & 1 ? DATA : 0)) << 16 |
         (uint32_t)(b & 1 ? DATA : 0) << 24;
}

// Writes `bits` (a multiple of 2) of v, highest first, with the select lines in `sel`
inline uint32_t *putBits(uint32_t *w, uint32_t v, int bits, uint8_t sel) {
  static constexpr uint32_t T[4] = {twoBits(0), twoBits(1), twoBits(2), twoBits(3)};
  const uint32_t s = rep(sel);
  for (int i = bits - 2; i >= 0; i -= 2) *w++ = T[(v >> i) & 3] | s;
  return w;
}
// 4 bytes without clock: first nothing selected, the last byte already selects the next chip
constexpr uint32_t gap(uint8_t nextSel) { return (rep(IDLE) & 0x00FFFFFFu) | (uint32_t)nextSel << 24; }

// One slot. dacA / dacB = 24-bit frames for the DAC8562. cvChip = 0 or 1 (which DAC124S085) with
// its 16-bit frame, or -1: no CV this time (the clock runs, but no chip listens). audioChip / audio =
// the same for the CV jack that plays samples.
inline uint8_t cvSelect(int chip) { return chip == 0 ? IDLE & ~SEL_CV1 : chip == 1 ? IDLE & ~SEL_CV2 : IDLE; }
inline void putSlot(uint32_t *w, uint32_t dacA, uint32_t dacB, int cvChip, uint16_t cv, int audioChip = -1,
                    uint16_t audio = 0) {
  constexpr uint8_t V = IDLE & ~SEL_VOCT;
  const uint8_t c = cvSelect(cvChip), d = cvSelect(audioChip);
  uint32_t *end = w + SLOT_WORDS;
  *w++ = gap(V);
  w = putBits(w, dacA, 24, V);
  *w++ = gap(V);
  w = putBits(w, dacB, 24, V);
  *w++ = gap(c);
  w = putBits(w, cvChip < 0 ? 0 : cv, 16, c);
  *w++ = gap(d);
  w = putBits(w, audioChip < 0 ? 0 : audio, 16, d);
  while (w < end) *w++ = rep(IDLE);
}

inline uint32_t dac8562Frame(int ch, uint16_t code) { return (uint32_t)(0x18 | (ch & 1)) << 16 | code; }  // write + update
inline uint16_t dac124Frame(int ch, uint16_t code) { return (uint16_t)((ch & 3) << 14 | 1 << 12 | (code & 0x0FFF)); }

// Which DAC chip and channel drive CV output i (0..7 = CV1..CV8, left to right on the panel)?
// v3.35.2: the jacks do NOT sit on the panel in the order of their part numbers. Left to right
// they are J10 J14 J12 J16 J11 J15 J13 J17 (positions in the V2 board file). So the left half is
// chip 0 (IC7), the right half chip 1 (IC11), and in each half the channels come as A, C, B, D.
// Until v3.35.1 the firmware took them in J-number order: CV2 came out of the 5th jack.
constexpr int CV_COUNT = 8;
constexpr int cvChip(int i) { return (i >> 2) & 1; }
constexpr int cvChannel(int i) { return (i & 1) << 1 | ((i >> 1) & 1); }  // 0 1 2 3 -> A C B D
// The place of CV i in J-number order (J10 = 0 .. J17 = 7): the bring-up firmware stores its
// calibration that way.
constexpr int cvJackIndex(int i) { return cvChannel(i) * 2 + cvChip(i); }

// Where are we in the ring? The DMA walks through BLOCKS blocks, round and round. `playing` = the
// block it sends now, `next` = the block we fill next.
inline int blocksToFill(int next, int playing, int blocks) { return (playing - next + blocks) % blocks; }

}  // namespace dacstream
