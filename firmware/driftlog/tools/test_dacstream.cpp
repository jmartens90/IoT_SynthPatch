// Plays the byte stream of dacstream.h into model DAC chips and checks what they understood.
//   g++ -std=c++17 -Wall -Iinclude tools/test_dacstream.cpp -o /tmp/t && /tmp/t
#undef NDEBUG
#include "dacstream.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace dacstream;

// A chip listens while its select line is low and reads the data line when the clock falls.
// It needs all its bits; a shorter frame is ignored (both data sheets say so).
struct Chip {
  int bits;
  uint8_t sel;
  std::vector<uint32_t> got;
  int n = 0, highFor = 99, ignored = 0;
  uint32_t v = 0;
  uint8_t prev = IDLE;
  void byte(uint8_t b) {
    bool was = !(prev & sel), now = !(b & sel);
    if (now && !was) {
      assert(highFor >= 2);        // the select line was high long enough (2 x 312 ns)
      assert(!(b & CLK));          // and fell while the clock was low
      n = 0, v = 0;
    }
    if (!now && was && n > 0 && n < bits) ignored++;
    highFor = now ? 0 : highFor + 1;
    if (now && was && (prev & CLK) && !(b & CLK)) {
      assert((prev & DATA) == (b & DATA));  // the data stands still when the clock falls
      if (n < bits) v = v << 1 | (b & DATA ? 1 : 0);
      if (++n == bits) got.push_back(v);
      assert(n <= bits);
    }
    prev = b;
  }
};

int main() {
  Chip v{24, SEL_VOCT, {}}, c1{16, SEL_CV1, {}}, c2{16, SEL_CV2, {}};
  std::vector<uint32_t> wantV, want1, want2;
  std::vector<uint32_t> firstClk;
  for (int s = 0; s < 5000; s++) {
    uint32_t w[SLOT_WORDS];
    uint16_t a = rand(), b = rand(), code = rand() & 0xFFF;
    int chip = rand() % 3 - 1, ch = rand() & 3;
    int chip2 = s % 7 ? 1 : -1;  // the CV jack that plays samples: CV8, or none
    uint16_t code2 = rand() & 0xFFF;
    putSlot(w, dac8562Frame(0, a), dac8562Frame(1, b), chip, dac124Frame(ch, code), chip2, dac124Frame(3, code2));
    wantV.push_back(0x180000u | a);
    wantV.push_back(0x190000u | b);
    if (chip == 0) want1.push_back(ch << 14 | 0x1000 | code);
    if (chip == 1) want2.push_back(ch << 14 | 0x1000 | code);
    if (chip2 == 1) want2.push_back(3 << 14 | 0x1000 | code2);
    const uint8_t *p = (const uint8_t *)w;  // little endian, like the ESP32
    for (int i = 0; i < SLOT_BYTES; i++) {
      v.byte(p[i]), c1.byte(p[i]), c2.byte(p[i]);
      // the clock pattern is the same in every slot
      if (s == 0) firstClk.push_back(p[i] & CLK);
      else assert(firstClk[i] == (uint32_t)(p[i] & CLK));
    }
  }
  assert(v.got == wantV && c1.got == want1 && c2.got == want2);
  assert(!v.ignored && !c1.ignored && !c2.ignored);

  // the pins are switched to the stream at a random moment: a half frame must change nothing
  for (int start = 0; start < SLOT_BYTES; start++) {
    uint32_t w[SLOT_WORDS * 2];
    putSlot(w, dac8562Frame(0, 0x1234), dac8562Frame(1, 0x5678), 0, dac124Frame(2, 0x9AB));
    putSlot(w + SLOT_WORDS, dac8562Frame(0, 0x1234), dac8562Frame(1, 0x5678), 0, dac124Frame(2, 0x9AB));
    int n = 0;
    bool low = false;
    uint8_t prev = IDLE;
    for (int i = start; i < SLOT_BYTES * 2; i++) {
      uint8_t b = ((const uint8_t *)w)[i];
      if (b & SEL_VOCT) assert(n == 0 || n == 24 || !low || n < 24), n = 0;
      low = !(b & SEL_VOCT);
      if (low && (prev & CLK) && !(b & CLK) && !(prev & SEL_VOCT)) n++;
      assert(n <= 24);
      prev = b;
    }
  }
  // CV1..CV8 = the jacks from left to right. J10 J12 J14 J16 = chip 0 channel A B C D, J11 J13 J15 J17 = chip 1.
  const int J[CV_COUNT] = {10, 14, 12, 16, 11, 15, 13, 17};
  for (int i = 0; i < CV_COUNT; i++) {
    assert(cvChip(i) == (J[i] - 10) % 2 && cvChannel(i) == (J[i] - 10) / 2);
    assert(cvJackIndex(i) == J[i] - 10);
  }
  assert(blocksToFill(0, 0, 12) == 0);  // full
  assert(blocksToFill(0, 3, 12) == 3);
  assert(blocksToFill(11, 1, 12) == 2);
  printf("all dacstream tests passed\n");
}
