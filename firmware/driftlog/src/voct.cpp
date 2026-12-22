#include "voct.h"

#include <Preferences.h>
#include <SPI.h>
#include <esp_ipc.h>
#include <soc/gpio_struct.h>
#include <soc/spi_struct.h>
#include <xtensa/core-macros.h>

#include "pins.h"

namespace voct {

static SPIClass bus(HSPI);
// The CV bus is used by the control task (drift loop -> V/oct) and the 1 kHz modulation task
// (CV outs, MIDI pitch, LEDs). One lock, taken around every SPI frame.
static SemaphoreHandle_t busMtx = nullptr;
static void taskBusEnter();
static void taskBusLeave();
struct BusLock {
  BusLock() {
    xSemaphoreTake(busMtx, portMAX_DELAY);
    taskBusEnter();  // keeps the oscillator interrupt off the bus (see below)
  }
  ~BusLock() {
    taskBusLeave();
    xSemaphoreGive(busMtx);
  }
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

// ---------------------------------------------------------------- V/oct oscillator (v3.17.2)
// 3.17 and 3.17.1 woke a task 20,000 times a second on core 1. Core 1 is already busy with the
// 1 kHz engine, so the web server and the rest starved and the module looked frozen.
// Now the whole sample is made inside the timer interrupt, which costs only a few microseconds:
//   - the interrupt runs on core 1 since 3.17.8 (set up there with esp_ipc); on core 0 the screen
//     task delayed it
//   - integer maths only: the ESP32 must not use the floating point unit inside an interrupt
//     (it would silently corrupt the float registers of the task it interrupted)
//   - the SPI registers are written directly (no Arduino functions, no mutex: an interrupt may
//     not wait). If a task is using the bus just now, this sample is left out.
//   - the DAC8562 gets its frame at 10 MHz; every task transaction sets its own speed and mode
//     again, so this does not disturb the CV DACs.
//   - the phase is a 32-bit number that wraps around: 0 = start of the cycle, 2^32 = the end.
//     Adding `inc` every sample gives the frequency: inc = hz / rate * 2^32.
namespace {
struct Osc {
  volatile bool on = false;
  volatile uint32_t inc = 0;
  volatile int32_t centre = 0;  // DAC code for the middle of the wave
  volatile int32_t gainTarget = 0;  // DAC codes for a full +1.0 of the wave, as asked
  int32_t gain = 0;                  // the same, but glided there sample by sample (v3.17.6)
  volatile uint8_t shape = 0;
  volatile uint8_t dac = 0;  // DAC8562 channel (0 = A, 1 = B), after the pairing swap
  float hz = 0;  // only for showing
  uint32_t phase = 0;
};
Osc osc[2];
hw_timer_t *oscTimer = nullptr;
volatile spi_dev_t *spiDev = nullptr;  // the bus's registers
uint32_t div10 = 0;                    // SPI clock register value for 10 MHz
volatile uint32_t oscSkips = 0;
volatile uint32_t oscLoadPct = 0;  // share of core 1 the interrupt used in the last second
volatile uint32_t isrCycles = 0, isrCount = 0;
volatile uint32_t loadStart = 0;
volatile uint32_t step = 1;  // 1 = every timer tick (20 kHz), 2 = every other (10 kHz)
volatile uint32_t tickN = 0;
int16_t sineQ[257];  // one sine cycle, -32767..32767, plus the first point again
bool timerRunning = false;
volatile int taskBus = 0, isrBus = 0;  // who is using the SPI bus (see BusLock)
// v3.17.3: a sample the interrupt could not write because a task had the bus. The task writes
// it itself when it lets go of the bus, a few microseconds late instead of 50 us missing.
// Bit 16 = "waiting", bits 0..15 = the DAC code.
volatile uint32_t pend[2] = {0, 0};
volatile uint32_t pendTick[2] = {0, 0};  // v3.17.7: which timer tick that sample belongs to
}  // namespace
static void IRAM_ATTR spiFrame(uint32_t w);
static void IRAM_ATTR dacModeForOsc();

// A task's BusLock also says "I'm on the bus" so the interrupt keeps its hands off, and waits
// for an interrupt that is already halfway through its frame (at most a few microseconds).
static void taskBusEnter() {
  taskBus = 1;
  __sync_synchronize();
  while (isrBus) {
  }
}
static void taskBusLeave() {
  // write a sample the interrupt had to leave for us (the interrupt can't touch the bus now)
  bool modeSet = false;
  for (int ch = 0; ch < 2; ch++) {
    uint32_t p = __atomic_exchange_n(&pend[ch], 0u, __ATOMIC_SEQ_CST);
    if (!(p & 0x10000)) continue;
    // v3.17.7 bug fix: only a sample from this tick or the one before. Before, a sample the
    // interrupt left just as the task let go stayed waiting until the NEXT time a task used the
    // bus (the next gate or envelope), and was then written out of turn: a click on every gate.
    if (tickN - pendTick[ch] > 1) continue;
    if (!modeSet) {
      dacModeForOsc();
      modeSet = true;
    }
    GPIO.out_w1tc = 1UL << PIN_CS_DAC_VOCT;
    spiFrame(((uint32_t)(0x18 | osc[ch].dac) << 16) | (p & 0xFFFF));
    GPIO.out_w1ts = 1UL << PIN_CS_DAC_VOCT;
  }
  __sync_synchronize();
  taskBus = 0;
}

static inline int32_t IRAM_ATTR waveQ(uint32_t phase, uint8_t shape) {
  int32_t p = phase >> 16;  // 0..65535
  switch (shape) {
    case 1:  // triangle: -1 up to +1 at half, back down
      return p < 32768 ? 2 * p - 32768 : 98303 - 2 * p;
    case 2:  // saw: falls from +1 to -1
      return 32767 - p;
    case 3:  // square
      return p < 32768 ? 32767 : -32767;
    default: {  // sine from the table, in between two points by linear interpolation
      uint32_t i = phase >> 24, f = (phase >> 8) & 0xFFFF;
      int32_t a = sineQ[i], b = sineQ[i + 1];
      return a + (((b - a) * (int32_t)f) >> 16);
    }
  }
}

static void IRAM_ATTR dacModeForOsc() {
  spiDev->clock.val = div10;
  spiDev->misc.ck_idle_edge = 0;  // SPI mode 1, like the DAC8562 wants
  spiDev->user.ck_out_edge = 1;
}

static void IRAM_ATTR spiFrame(uint32_t w) {
  // the same steps as Arduino's spiTransferBitsNL, without its checks: 24 bits, MSB first
  spiDev->ms_dlen.ms_data_bitlen = 23;  // ESP32-S3: one length register for both directions
  spiDev->data_buf[0] = ((w >> 16) & 0xFF) | (w & 0xFF00) | ((w & 0xFF) << 16);  // byte order
  spiDev->cmd.update = 1;
  while (spiDev->cmd.update) {
  }
  spiDev->cmd.usr = 1;
  while (spiDev->cmd.usr) {
  }
}

static void IRAM_ATTR onOscTimer() {
  uint32_t c0 = xthal_get_ccount();
  if (++tickN % step) return;
  bool act[2] = {osc[0].on, osc[1].on};
  uint16_t code[2] = {0, 0};
  for (int ch = 0; ch < 2; ch++) {
    if (!act[ch]) continue;
    Osc &o = osc[ch];
    o.phase += o.inc * step;  // also when the write is skipped: the pitch stays exact
    // The level (VCA envelope) only changes once per millisecond. Jumping there in one step made
    // a click at every change: a rhythmic crackle. So glide: each sample 1/32 of the way, which
    // reaches the new level in ~5 ms and is smooth enough to hear as a normal envelope.
    o.gain += (o.gainTarget - o.gain) / 32;
    if (o.gain != o.gainTarget && abs(o.gainTarget - o.gain) < 32) o.gain = o.gainTarget;
    int32_t c = o.centre + (int32_t)(((int64_t)o.gain * waveQ(o.phase, o.shape)) >> 15);
    code[ch] = (uint16_t)(c < 0 ? 0 : c > 65535 ? 65535 : c);
  }
  // claim the bus, unless a task has it
  isrBus = 1;
  __sync_synchronize();
  if (taskBus) {
    isrBus = 0;
    oscSkips++;
    for (int ch = 0; ch < 2; ch++)
      if (act[ch]) {
        pendTick[ch] = tickN;
        pend[ch] = 0x10000u | code[ch];  // the task writes it when it is done
      }
  } else {
    dacModeForOsc();
    for (int ch = 0; ch < 2; ch++) {
      if (!act[ch]) continue;
      GPIO.out_w1tc = 1UL << PIN_CS_DAC_VOCT;  // chip select low
      spiFrame(((uint32_t)(0x18 | osc[ch].dac) << 16) | code[ch]);  // write + update DAC A or B
      GPIO.out_w1ts = 1UL << PIN_CS_DAC_VOCT;  // high: the DAC takes the value
      pend[ch] = 0;  // an older waiting sample is out of date now
    }
    __sync_synchronize();
    isrBus = 0;
  }
  // CPU watch: cycles used, once a second (240 MHz -> 240,000,000 cycles)
  uint32_t c1 = xthal_get_ccount();
  isrCycles += c1 - c0 + 400;  // + the interrupt entry and exit
  if (c1 - loadStart >= 240000000u) {
    oscLoadPct = isrCycles / 2400000u;
    if (oscLoadPct > 25 && step == 1) step = 2;      // too heavy: 10 kHz
    else if (oscLoadPct < 8 && step == 2) step = 1;  // plenty of room again: 20 kHz
    isrCycles = 0;
    loadStart = c1;
  }
}

// v3.17.8: runs on core 1 (through esp_ipc), so the timer interrupt is placed on core 1. On
// core 0 the screen task kept delaying it: rhythmic plops that stopped with the screen off.
static void startTimerOnCore1(void *) {
  oscTimer = timerBegin(3, 80, true);  // 80 MHz / 80 = 1 MHz: one count per microsecond
  // v3.17.5: IRAM flag = the interrupt keeps running while the flash is being written (log,
  // settings); without it every flash write left a gap in the audio (a crackle). Level 3 = the
  // highest level a C function may use, so other interrupts can't delay it as much.
  timerAttachInterruptFlag(oscTimer, &onOscTimer, false, ESP_INTR_FLAG_IRAM | ESP_INTR_FLAG_LEVEL3);
  timerAlarmWrite(oscTimer, 1000000 / OSC_RATE, true);
}

static bool halted = false;  // set for a firmware update: the oscillator stays off

void oscHalt() {
  halted = true;
  osc[0].on = osc[1].on = false;
  pend[0] = pend[1] = 0;
  if (oscTimer && timerRunning) timerAlarmDisable(oscTimer);
  timerRunning = false;
}

void oscSet(int ch, bool on, float hz, float amp, uint8_t shape) {
  ch &= 1;
  if (halted) return;
  if (!oscTimer) {  // first use: the sine table, the SPI registers and the timer
    for (int i = 0; i <= 256; i++) sineQ[i] = (int16_t)lroundf(32767.0f * sinf(i * 6.2831853f / 256.0f));
    spiDev = *(volatile spi_dev_t **)bus.bus();  // first member of Arduino's spi_t
    div10 = spiFrequencyToClockDiv(10000000);
    loadStart = xthal_get_ccount();
    esp_ipc_call_blocking(1, startTimerOnCore1, nullptr);
    if (!oscTimer) return;
  }
  if (hz < 0) hz = 0;
  if (hz > OSC_RATE * 0.2f) hz = OSC_RATE * 0.2f;  // max 4 kHz: also fine at 10 kHz
  if (amp < 0) amp = 0;
  if (amp > 5.0f) amp = 5.0f;
  // work out the DAC codes here, in a task, where floats are allowed
  int d = dacCh(ch);
  // the middle of the wave is code-scale 5 V: 0 V at the jack when bipolar (SW3 subtracts
  // 5 V after the DAC), +5 V when unipolar
  const float mid = 5.0f;
  // v3.17.3: no longer switched off while the numbers change (that gave a click on every pitch
  // or level update); a sample with half-old, half-new numbers is inaudible
  osc[ch].centre = lroundf(calA[d] * mid + calB[d]);
  osc[ch].gainTarget = lroundf(calA[d] * amp);
  osc[ch].inc = (uint32_t)(hz / OSC_RATE * 4294967296.0);
  osc[ch].hz = hz;
  osc[ch].shape = shape & 3;
  osc[ch].dac = d;
  osc[ch].on = on;
  if (!on) pend[ch] = 0;  // a waiting sample must not overwrite the normal V/oct voltage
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
  // v3.17.4: while an oscillator runs, every CV frame on the shared bus can be heard as a tiny
  // click on the audio. So small changes (LFOs, slow envelopes) are written at most every 4 ms;
  // big jumps (gates, envelope attacks) still go out at once.
  if (osc[0].on || osc[1].on) {
    static uint32_t lastMs[8];
    uint32_t now = millis();
    if (now - lastMs[i] < 4 && abs(code - lastCode[i]) < 200) return;
    lastMs[i] = now;
  }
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
