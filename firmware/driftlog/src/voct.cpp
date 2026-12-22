#include "voct.h"

#include <Preferences.h>
#include <SPI.h>

#include "pins.h"

namespace voct {

static SPIClass bus(HSPI);
// The CV bus is used by the control task (drift loop -> V/oct) and the 1 kHz modulation task
// (CV outs, MIDI pitch, LEDs). One lock, taken around every SPI frame.
static SemaphoreHandle_t busMtx = nullptr;
struct BusLock {
  BusLock() { xSemaphoreTake(busMtx, portMAX_DELAY); }
  ~BusLock() { xSemaphoreGive(busMtx); }
};
static bool bi = false;
static bool swap_ = true;  // V/oct pairing, see voct.h
// The DAC8562 channel (0 = A = J23, 1 = B = J22) for a V/oct channel (0 = with in L, 1 = with in R)
static int dacCh(int ch) { return swap_ ? 1 - ch : ch; }
// CV outs: code = a * volts + b (from the bring-up firmware's `cal` if it was run).
struct Cal {
  float a, b;
};
static Cal cvCal[8];
static int16_t lastCode[8];
static float lastV[2] = {0, 0};
// code = a * V + b on the 0..10 V scale. Nominal: DAC 0..5 V (16 bit), x2 on the analog board.
// If the bring-up firmware's `cal` was run, its V/oct A/B lines are used instead.
static float calA[2] = {65536.0f / 10.0f, 65536.0f / 10.0f}, calB[2] = {0, 0};

static void dac8562(uint8_t cmd, uint16_t data) {
  BusLock lk;
  bus.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE1));
  digitalWrite(PIN_CS_DAC_VOCT, LOW);
  bus.transfer(cmd);
  bus.transfer16(data);
  digitalWrite(PIN_CS_DAC_VOCT, HIGH);
  bus.endTransaction();
}

static void dac124(int cs, uint8_t ch, uint16_t code) {
  BusLock lk;
  bus.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE1));
  digitalWrite(cs, LOW);
  bus.transfer16(((ch & 3) << 14) | (1 << 12) | (code & 0x0FFF));
  digitalWrite(cs, HIGH);
  bus.endTransaction();
}

void begin() {
  busMtx = xSemaphoreCreateMutex();
  for (int pin : {PIN_CS_DAC_LFO1, PIN_CS_DAC_LFO2, PIN_CS_DAC_VOCT}) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);
  }
  pinMode(PIN_TLC_LE, OUTPUT);
  digitalWrite(PIN_TLC_LE, LOW);
  pinMode(PIN_TLC_OE, OUTPUT);
  digitalWrite(PIN_TLC_OE, HIGH);  // mute LEDs off
  bus.begin(PIN_BUS_SCLK, -1, PIN_BUS_MOSI, -1);

  // Nominal CV calibration: 12 bit over 10 V, bipolar outputs have 0 V at mid-scale.
  for (int i = 0; i < 8; i++) {
    cvCal[i] = {4096.0f / 10.0f, CV_BIPOLAR[i] ? 2048.0f : 0.0f};
    lastCode[i] = -1;
  }
  Preferences p;
  if (p.begin("cvcal", true)) {
    Cal cal[10];
    if (p.getBytesLength("cal") == sizeof(cal)) {
      p.getBytes("cal", cal, sizeof(cal));
      for (int i = 0; i < 2; i++) {
        calA[i] = cal[8 + i].a;
        calB[i] = cal[8 + i].b;
      }
      for (int i = 0; i < 8; i++) cvCal[i] = cal[i];
    }
    p.end();
  }
  if (p.begin("drift", true)) {
    bi = p.getBool("bipolar", false);
    swap_ = p.getBool("vswap", true);
    p.end();
  }

  // 8 CV outs: 0 V.
  for (int i = 0; i < 8; i++) setCv(i, 0.0f);

  dac8562(0x28, 0x0001);  // reset
  delay(1);
  dac8562(0x20, 0x0003);  // power up A and B
  dac8562(0x38, 0x0001);  // internal 2.5 V reference on
  dac8562(0x02, 0x0000);  // gain 2 on both -> 0..5 V
  dac8562(0x30, 0x0003);  // LDAC inactive
  setVolts(0, 0);
  setVolts(1, 0);
}

// ---------------------------------------------------------------- V/oct oscillator (v3.17)
// How it works:
//   - hardware timer 3 fires every 50 us (20 kHz) and only wakes the task "osc" (an interrupt
//     must be short: no SPI there)
//   - the task moves each oscillator's phase on, works out the sample and writes it to the DAC
//   - the phase is a 32-bit number that wraps around: 0 = start of the cycle, 2^32 = the end.
//     Adding `inc` every sample gives the frequency: inc = hz / 20000 * 2^32. Integer
//     wrap-around makes that exact and drift-free.
//   - saw and square get a "polyBLEP": a tiny correction right at the jump that removes most
//     of the harsh aliasing a sharp edge makes at a low sample rate.
//   - the bus is shared with the CV DACs: if they are writing just now, this sample is left out
//     (the DAC holds the previous one for 50 us) instead of making them wait.
namespace {
struct Osc {
  volatile bool on = false;
  volatile uint32_t inc = 0;
  volatile float amp = 0;
  volatile uint8_t shape = 0;
  float hz = 0;  // only for showing
  uint32_t phase = 0;
};
Osc osc[2];
TaskHandle_t oscTask = nullptr;
hw_timer_t *oscTimer = nullptr;
volatile uint32_t oscSkips = 0;
volatile uint32_t oscLoadPct = 0;  // share of core 1 the oscillator used in the last second
uint32_t div4 = 0;                 // SPI clock divider for 4 MHz, worked out once
uint32_t step = 1;                 // 1 = every timer tick (20 kHz), 2 = every other (10 kHz)
float sineTab[257];  // one cycle + the first point again, so i + 1 always exists
bool timerRunning = false;
}  // namespace

static void IRAM_ATTR onOscTimer() {
  BaseType_t woke = pdFALSE;
  vTaskNotifyGiveFromISR(oscTask, &woke);
  if (woke) portYIELD_FROM_ISR();
}

// polyBLEP: t = phase 0..1, dt = phase step per sample
static inline float polyBlep(float t, float dt) {
  if (t < dt) {
    t /= dt;
    return t + t - t * t - 1.0f;
  }
  if (t > 1.0f - dt) {
    t = (t - 1.0f) / dt;
    return t * t + t + t + 1.0f;
  }
  return 0.0f;
}

static float wave(const Osc &o) {
  const float k = 1.0f / 4294967296.0f;
  float ph = o.phase * k, dt = o.inc * k;
  switch (o.shape) {
    case 1:  // triangle: up, then down
      return 1.0f - 4.0f * fabsf(ph - 0.5f);
    case 2:  // saw: falls from +1 to -1, with the jump smoothed
      return 1.0f - 2.0f * ph + polyBlep(ph, dt);
    case 3: {  // square: two jumps per cycle
      float ph2 = ph + 0.5f;
      if (ph2 >= 1.0f) ph2 -= 1.0f;
      return (ph < 0.5f ? 1.0f : -1.0f) + polyBlep(ph, dt) - polyBlep(ph2, dt);
    }
    default: {  // sine from the table, in between two points by linear interpolation
      float x = ph * 256.0f;
      int i = (int)x;
      float f = x - i;
      return sineTab[i] + (sineTab[i + 1] - sineTab[i]) * f;
    }
  }
}

// v3.17.1: the first version froze the module. It wrote at 10 MHz while the CV DACs use 4 MHz,
// and the Arduino SPI library works out the clock divider again (a slow search) every time the
// speed changes: twice per sample. Now the oscillator uses the same 4 MHz, sends each 24-bit
// frame in one go with the low-level functions, and watches its own CPU use: above 35 % of the
// core it drops to every other sample (10 kHz) so the rest of the module keeps running.
static void oscLoop(void *) {
  uint32_t busyUs = 0, winStart = micros(), tick = 0;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  // sleep until the timer says "next sample"
    if (++tick % step) continue;              // reduced rate: skip this tick
    uint32_t t0 = micros();
    uint16_t code[2];
    bool act[2];
    for (int ch = 0; ch < 2; ch++) {
      Osc &o = osc[ch];
      act[ch] = o.on;
      if (!act[ch]) continue;
      o.phase += o.inc * step;  // always, also when the write is skipped: the pitch stays exact
      float v = (bi ? 0.0f : 5.0f) + o.amp * wave(o);
      float scale = bi ? v + 5.0f : v;
      int d = dacCh(ch);
      long c = lroundf(calA[d] * scale + calB[d]);
      code[ch] = (uint16_t)(c < 0 ? 0 : c > 65535 ? 65535 : c);
    }
    if (!act[0] && !act[1]) continue;
    if (xSemaphoreTake(busMtx, 0) == pdTRUE) {
      spiTransaction(bus.bus(), div4, SPI_MODE1, SPI_MSBFIRST);
      for (int ch = 0; ch < 2; ch++) {
        if (!act[ch]) continue;
        digitalWrite(PIN_CS_DAC_VOCT, LOW);
        // one 24-bit frame: command (write + update DAC A or B), then the 16-bit code
        spiTransferBitsNL(bus.bus(), ((uint32_t)(0x18 | dacCh(ch)) << 16) | code[ch], nullptr, 24);
        digitalWrite(PIN_CS_DAC_VOCT, HIGH);
      }
      spiEndTransaction(bus.bus());
      xSemaphoreGive(busMtx);
    } else {
      oscSkips++;  // the CV DACs are writing: skip this sample
    }
    // CPU watch, once a second
    uint32_t now = micros();
    busyUs += now - t0 + 6;  // + ~6 us for the interrupt and the task switch
    if (now - winStart >= 1000000) {
      oscLoadPct = busyUs / ((now - winStart) / 100);
      if (oscLoadPct > 35 && step == 1) step = 2;      // too heavy: 10 kHz
      else if (oscLoadPct < 12 && step == 2) step = 1;  // plenty of room again: 20 kHz
      busyUs = 0;
      winStart = now;
    }
  }
}

void oscSet(int ch, bool on, float hz, float amp, uint8_t shape) {
  ch &= 1;
  if (!oscTask) {  // first use: the sine table, the task (core 1, above the engine) and the timer
    for (int i = 0; i <= 256; i++) sineTab[i] = sinf(i * 6.2831853f / 256.0f);
    div4 = spiFrequencyToClockDiv(4000000);  // the same speed as the CV DACs: no re-calculation
    xTaskCreatePinnedToCore(oscLoop, "osc", 3072, nullptr, 6, &oscTask, 1);
    oscTimer = timerBegin(3, 80, true);  // 80 MHz / 80 = 1 MHz: one count per microsecond
    timerAttachInterrupt(oscTimer, &onOscTimer, true);
    timerAlarmWrite(oscTimer, 1000000 / OSC_RATE, true);
  }
  if (hz < 0) hz = 0;
  if (hz > OSC_RATE * 0.45f) hz = OSC_RATE * 0.45f;  // below half the sample rate
  float maxAmp = 5.0f;
  osc[ch].inc = (uint32_t)(hz / OSC_RATE * 4294967296.0);
  osc[ch].hz = hz;
  osc[ch].amp = amp < 0 ? 0 : amp > maxAmp ? maxAmp : amp;
  osc[ch].shape = shape & 3;
  osc[ch].on = on;
  bool any = osc[0].on || osc[1].on;
  if (any && !timerRunning) timerAlarmEnable(oscTimer);
  if (!any && timerRunning) timerAlarmDisable(oscTimer);
  timerRunning = any;
}
bool oscOn(int ch) { return osc[ch & 1].on; }
float oscHz(int ch) { return osc[ch & 1].on ? osc[ch & 1].hz : 0; }
uint32_t oscSkipped() { return oscSkips; }
uint32_t oscLoad() { return oscLoadPct; }
uint32_t oscRate() { return OSC_RATE / step; }

void setVolts(int ch, float v) {
  ch &= 1;
  v = constrain(v, minVolts(), maxVolts());
  lastV[ch] = v;
  if (osc[ch].on) return;  // the oscillator owns this jack now
  float scale = bi ? v + 5.0f : v;  // SW3 = VREF_BUF subtracts 5 V after the DAC
  int d = dacCh(ch);
  long code = lroundf(calA[d] * scale + calB[d]);  // the calibration belongs to the jack
  dac8562(0x18 | d, (uint16_t)constrain(code, 0L, 65535L));  // write + update DAC A or B
}

float volts(int ch) { return lastV[ch & 1]; }
float minVolts() { return bi ? -5.0f : 0.0f; }
float maxVolts() { return bi ? 5.0f : 10.0f; }

void setBipolar(bool b) {
  bi = b;
  Preferences p;
  if (p.begin("drift", false)) {
    p.putBool("bipolar", b);
    p.end();
  }
  setVolts(0, lastV[0]);
  setVolts(1, lastV[1]);
}
bool bipolar() { return bi; }

void setSwapped(bool s) {
  swap_ = s;
  Preferences p;
  if (p.begin("drift", false)) {
    p.putBool("vswap", s);
    p.end();
  }
  setVolts(0, lastV[0]);  // each channel's voltage moves to its new jack
  setVolts(1, lastV[1]);
}
bool swapped() { return swap_; }
const char *jack(int ch) { return dacCh(ch & 1) == 0 ? "J23" : "J22"; }

// CV out i (0..7 = J10..J17): which DAC chip and channel. Even jacks are on IC7, odd on IC11.
// J10/J11 = channel A, J12/J13 = B, J14/J15 = C, J16/J17 = D.
void setCv(int i, float v) {
  if (i < 0 || i > 7) return;
  v = constrain(v, cvMin(i), cvMax(i));
  long code = constrain(lroundf(cvCal[i].a * v + cvCal[i].b), 0L, 4095L);
  if (code == lastCode[i]) return;  // unchanged: save the bus time
  lastCode[i] = code;
  dac124((i & 1) ? PIN_CS_DAC_LFO2 : PIN_CS_DAC_LFO1, i / 2, code);
}
float cvMin(int i) { return CV_BIPOLAR[i & 7] ? -5.0f : 0.0f; }
float cvMax(int i) { return CV_BIPOLAR[i & 7] ? 5.0f : 10.0f; }

// TLC5916 mute LEDs. It has no chip select: every DAC frame also shifts through it, but its
// outputs only change on a pulse on LE. So shift our 8 bits and pulse LE in one locked step.
void setLeds(uint8_t mask) {
  BusLock lk;
  bus.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
  bus.transfer(mask);  // OUT7 first ... OUT0 last (bit 0 = DS4 = mute LED 1)
  digitalWrite(PIN_TLC_LE, HIGH);
  delayMicroseconds(1);
  digitalWrite(PIN_TLC_LE, LOW);
  bus.endTransaction();
  digitalWrite(PIN_TLC_OE, LOW);  // outputs on (after the first valid latch)
}

}  // namespace voct
