#include "panel.h"

#include "Hot.h"
#include "pins.h"

#include <soc/gpio_reg.h>

namespace panel {

// ---------------------------------------------------------------- encoder
// The EC11 gives two square waves 90 degrees apart (quadrature). Each valid change of the two
// pins moves a quarter step; the table says +1, -1 or 0 (a bounce / impossible jump).
static volatile int32_t quarterSteps = 0;
static volatile uint8_t encPrev = 0;

static void IRAM_ATTR encIsr() {  // IRAM_ATTR: interrupt code must live in fast internal RAM
  static const int8_t table[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
  uint8_t s = (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B);
  quarterSteps += table[(encPrev << 2) | s];
  encPrev = s;
}

int32_t encoderDetents() {
  // 4 quarter steps per click. Rounding toward the nearest click keeps it from flickering
  // between two values when the shaft rests exactly at a click.
  int32_t q = quarterSteps;
  return (q >= 0 ? q + 2 : q - 2) / 4;
}

// ---------------------------------------------------------------- debouncing
// A small class: one per button. It only accepts a new state after it was stable for 15 reads.
class Debounce {
 public:
  bool update(bool raw) {
    if (raw == state_) {
      count_ = 0;
    } else if (++count_ >= 15) {
      state_ = raw;
      count_ = 0;
    }
    return state_;
  }

 private:
  bool state_ = false;
  uint8_t count_ = 0;
};
static Debounce dbMute[8], dbMenu1, dbMenu2, dbEnc;

void begin() {
  pinMode(PIN_165_PL, OUTPUT);
  digitalWrite(PIN_165_PL, HIGH);
  pinMode(PIN_165_CP, OUTPUT);
  digitalWrite(PIN_165_CP, LOW);
  pinMode(PIN_165_Q7, INPUT);
  pinMode(PIN_ENC_A, INPUT_PULLUP);  // the PCB has 10k pull-ups too
  pinMode(PIN_ENC_B, INPUT_PULLUP);
  pinMode(PIN_ENC_SW, INPUT_PULLUP);
  encPrev = (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B);
  attachInterrupt(PIN_ENC_A, encIsr, CHANGE);
  attachInterrupt(PIN_ENC_B, encIsr, CHANGE);
}

// v3.60.1 This runs a thousand times a second. digitalWrite() and delayMicroseconds() made one reading take about
// 0.1 ms, a tenth of all the time there is. Writing to the pin registers directly takes a few nanoseconds; the
// 74HC165 needs less than 0.1 us per step, it gets 0.25.
static inline void pinSet(int pin, bool high) {
  if (pin < 32) REG_WRITE(high ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG, 1u << pin);
  else REG_WRITE(high ? GPIO_OUT1_W1TS_REG : GPIO_OUT1_W1TC_REG, 1u << (pin - 32));
}
static inline bool pinGet(int pin) {
  return pin < 32 ? REG_READ(GPIO_IN_REG) >> pin & 1 : REG_READ(GPIO_IN1_REG) >> (pin - 32) & 1;
}
static inline void quarterUs() {  // counts processor cycles, 240 in a microsecond
  const uint32_t from = ESP.getCycleCount();
  while (ESP.getCycleCount() - from < 60) {}
}

State HOT read() {
  // PL low copies all 24 inputs into the chain at the same moment; then clock them out.
  pinSet(PIN_165_PL, false);
  quarterUs();
  pinSet(PIN_165_PL, true);
  quarterUs();
  uint32_t raw = 0;
  for (int i = 0; i < 24; i++) {
    raw = (raw << 1) | (pinGet(PIN_165_Q7) ? 1 : 0);
    pinSet(PIN_165_CP, true);
    quarterUs();
    pinSet(PIN_165_CP, false);
    quarterUs();
  }
  // raw bits 23..16 = IC6 D7..D0 (gates), 15..8 = IC13 D7..D0 (mutes), 7..0 = IC17 (menu)
  uint8_t ic6 = raw >> 16, ic13 = raw >> 8, ic17 = raw;

  State st{};
  for (int j = 0; j < 8; j++) {
    if (!(ic6 & (1 << GATE_BIT[j]))) st.gates |= 1 << j;              // NPN inverts: low = gate high
    if (dbMute[j].update(!(ic13 & (1 << j)))) st.mutes |= 1 << j;     // buttons are active low
  }
  st.menu1 = dbMenu1.update(!(ic17 & 0x01));  // IC17 D0 = SW12
  st.menu2 = dbMenu2.update(!(ic17 & 0x02));  // IC17 D1 = SW13
  st.encButton = dbEnc.update(digitalRead(PIN_ENC_SW) == LOW);
  return st;
}

}  // namespace panel
