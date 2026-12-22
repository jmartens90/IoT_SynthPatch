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
    taskBusEnter();  // keeps the audio interrupt off the bus (see below)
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

// ---------------------------------------------------------------- audio on the V/oct jacks (v3.23)
// Drum samples (sampler.cpp) come out of the 16-bit DAC. Two parts work together:
//   1. the task "synth" (core 0) asks sampler::render() for blocks of 32 samples. It may use
//      floats and take its time: a ring buffer of 128 samples (6 ms) is ahead of the output.
//   2. the timer interrupt (core 1, 20,000 times a second) only takes the next sample out of
//      the ring and writes it to the DAC8562 through the SPI registers (10 MHz). It is tiny, so
//      nothing can delay it much, and it never uses floats (not allowed in an interrupt).
// Both only run while something plays. Between two hits the timer is off, so the web page, the
// screen and the CV outputs have the whole module to themselves. That is the big difference with
// the oscillator of v3.17..3.22, which used this path all the time.
//   - if a task is using the SPI bus just then, the sample waits and that task writes it when
//     it lets go (BusLock), unless it is already out of date
namespace {
constexpr int BLOCK = 32;    // samples made at once
constexpr int RING = 128;    // samples in the ring (a power of 2)
struct Jack {
  volatile bool on = false;   // this jack plays samples
  volatile uint8_t dac = 0;   // DAC8562 channel (0 = A, 1 = B), after the pairing swap
};
Jack jacks[2];
uint32_t ring[RING];          // one frame = code A (low 16 bits) + code B (high 16 bits)
volatile uint32_t wr = 0, rd = 0;
uint32_t lastFrame = 0;
AudioRender renderFn = nullptr;
TaskHandle_t synthTask = nullptr;
hw_timer_t *audioTimer = nullptr;
volatile spi_dev_t *spiDev = nullptr;  // the bus's registers
uint32_t div10 = 0;                    // SPI clock register value for 10 MHz
volatile uint32_t underruns = 0;
volatile bool timerRunning = false;
volatile bool halted = false;          // set for a firmware update: stays off until the restart
volatile int taskBus = 0, isrBus = 0;  // who is using the SPI bus (see BusLock)
// a sample the interrupt could not write because a task had the bus (bit 16 = waiting)
volatile uint32_t pend[2] = {0, 0};
volatile uint32_t pendTick[2] = {0, 0};  // which timer tick that sample belongs to
volatile uint32_t tickN = 0;
}  // namespace
static void IRAM_ATTR spiFrame(uint32_t w);
static void IRAM_ATTR dacModeForAudio();

// A task's BusLock also says "I'm on the bus" so the interrupt keeps its hands off, and waits
// for an interrupt that is already halfway through its frame (at most a few microseconds).
static void taskBusEnter() {
  taskBus = 1;
  __sync_synchronize();
  while (isrBus) {
  }
}
static void taskBusLeave() {
  bool modeSet = false;
  for (int ch = 0; ch < 2; ch++) {
    uint32_t p = __atomic_exchange_n(&pend[ch], 0u, __ATOMIC_SEQ_CST);
    if (!(p & 0x10000)) continue;
    if (tickN - pendTick[ch] > 1) continue;  // out of date: the next sample is already due
    if (!modeSet) {
      dacModeForAudio();
      modeSet = true;
    }
    GPIO.out_w1tc = 1UL << PIN_CS_DAC_VOCT;
    spiFrame(((uint32_t)(0x18 | jacks[ch].dac) << 16) | (p & 0xFFFF));
    GPIO.out_w1ts = 1UL << PIN_CS_DAC_VOCT;
  }
  __sync_synchronize();
  taskBus = 0;
}

static void IRAM_ATTR dacModeForAudio() {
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

static void IRAM_ATTR onAudioTimer() {
  tickN++;
  uint32_t frame = lastFrame;
  if (rd != wr) {
    frame = ring[rd & (RING - 1)];
    rd++;
    lastFrame = frame;
    if (wr - rd == RING / 2) {  // half empty: wake the synth task for more
      BaseType_t woke = pdFALSE;
      vTaskNotifyGiveFromISR(synthTask, &woke);
      if (woke) portYIELD_FROM_ISR();
    }
  } else {
    underruns++;  // the task fell behind: hold the last sample
  }
  bool act[2] = {jacks[0].on, jacks[1].on};
  uint16_t code[2] = {(uint16_t)frame, (uint16_t)(frame >> 16)};
  // claim the bus, unless a task has it
  isrBus = 1;
  __sync_synchronize();
  if (taskBus) {
    isrBus = 0;
    for (int ch = 0; ch < 2; ch++)
      if (act[ch]) {
        pendTick[ch] = tickN;
        pend[ch] = 0x10000u | code[ch];  // the task writes it when it is done
      }
  } else {
    dacModeForAudio();
    for (int ch = 0; ch < 2; ch++) {
      if (!act[ch]) continue;
      GPIO.out_w1tc = 1UL << PIN_CS_DAC_VOCT;  // chip select low
      spiFrame(((uint32_t)(0x18 | jacks[ch].dac) << 16) | code[ch]);  // write + update DAC A or B
      GPIO.out_w1ts = 1UL << PIN_CS_DAC_VOCT;  // high: the DAC takes the value
      pend[ch] = 0;
    }
    __sync_synchronize();
    isrBus = 0;
  }
}

// -1..+1 -> DAC code. The middle of the wave is 5 V on the 0..10 V scale: 0 V at the jack when
// SW3 is at -5..+5 V (the switch subtracts 5 V after the DAC), +5 V when it is at 0..10 V.
static uint16_t audioCode(int dac, float x) {
  float c = calA[dac] * (5.0f + 5.0f * x) + calB[dac];
  return (uint16_t)(c < 0 ? 0 : c > 65535 ? 65535 : (int32_t)(c + 0.5f));
}

static void makeBlock(const float *a, const float *b) {
  const float *in[2] = {a, b};
  uint16_t codes[2][BLOCK];
  for (int ch = 0; ch < 2; ch++) {
    int d = jacks[ch].dac;
    for (int i = 0; i < BLOCK; i++) codes[ch][i] = audioCode(d, in[ch][i]);
  }
  for (int i = 0; i < BLOCK; i++) ring[(wr + i) & (RING - 1)] = codes[0][i] | ((uint32_t)codes[1][i] << 16);
  __sync_synchronize();  // the samples must be in the ring before `wr` says so
  wr += BLOCK;
}

// The synth task: sleeps until audioWake(), then keeps the ring full until all is silent again.
static void synthLoop(void *) {
  float a[BLOCK], b[BLOCK];
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (halted || !(jacks[0].on || jacks[1].on) || !renderFn(a, b, BLOCK)) continue;  // nothing to play
    rd = wr = 0;  // the timer is off now, so nobody else looks at these
    makeBlock(a, b);
    int silent = 0;  // samples of silence made since the last sound
    while (!halted && silent <= RING) {  // until the ring holds nothing but silence
      while (wr - rd <= RING - BLOCK) {
        silent = renderFn(a, b, BLOCK) ? 0 : silent + BLOCK;
        makeBlock(a, b);
      }
      if (!timerRunning) {
        timerWrite(audioTimer, 0);
        timerRunning = true;
        timerAlarmEnable(audioTimer);
      }
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(3));  // until the ring is half empty
    }
    timerAlarmDisable(audioTimer);
    vTaskDelay(1);  // an interrupt that was already on its way is done after this
    timerRunning = false;
    xTaskNotifyGive(synthTask);  // a hit in the last few microseconds: look once more
  }
}

// runs on core 1 (through esp_ipc), so the timer interrupt is placed on core 1. On core 0 the
// screen task kept delaying it: rhythmic plops that stopped with the screen off (3.17.7).
static void startTimerOnCore1(void *) {
  audioTimer = timerBegin(3, 80, true);  // 80 MHz / 80 = 1 MHz: one count per microsecond
  // IRAM flag = the interrupt keeps running while the flash is being written (log, settings);
  // level 3 = the highest level a C function may use
  timerAttachInterruptFlag(audioTimer, &onAudioTimer, false, ESP_INTR_FLAG_IRAM | ESP_INTR_FLAG_LEVEL3);
  timerAlarmWrite(audioTimer, 1000000 / AUDIO_RATE, true);
}

void audioHalt() {
  halted = true;
  jacks[0].on = jacks[1].on = false;
  pend[0] = pend[1] = 0;
  if (audioTimer) timerAlarmDisable(audioTimer);
}

void audioBegin(AudioRender fn) { renderFn = fn; }

static void centre(int ch) {  // the jack at rest: the middle of the wave
  jacks[ch].dac = dacCh(ch);
  dac8562(0x18 | jacks[ch].dac, audioCode(jacks[ch].dac, 0));
}

void audioOn(int ch, bool on) {
  ch &= 1;
  if (halted || !renderFn || on == jacks[ch].on) return;
  if (on && !audioTimer) {  // first use: the SPI registers, the timer and the synth task
    spiDev = *(volatile spi_dev_t **)bus.bus();  // first member of Arduino's spi_t
    div10 = spiFrequencyToClockDiv(10000000);
    esp_ipc_call_blocking(1, startTimerOnCore1, nullptr);
    if (!audioTimer) return;
    xTaskCreatePinnedToCore(synthLoop, "synth", 4096, nullptr, 4, &synthTask, 0);
  }
  if (on) centre(ch);
  jacks[ch].on = on;
  if (!on) pend[ch] = 0;  // a waiting sample must not overwrite the normal V/oct voltage
}
void audioWake() {
  if (synthTask) xTaskNotifyGive(synthTask);
}
bool audioIsOn(int ch) { return jacks[ch & 1].on; }
bool audioPlaying() { return timerRunning; }
uint32_t audioUnderruns() { return underruns; }

void setVolts(int ch, float v) {
  ch &= 1;
  v = constrain(v, minVolts(), maxVolts());
  lastV[ch] = v;
  if (jacks[ch].on) return;  // the samples own this jack now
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
  for (int ch = 0; ch < 2; ch++)
    if (jacks[ch].on) centre(ch);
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
  for (int ch = 0; ch < 2; ch++)
    if (jacks[ch].on) centre(ch);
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
  // v3.17.4: while audio plays, every CV frame on the shared bus can be heard as a tiny
  // click on the audio. So small changes (LFOs, slow envelopes) are written at most every 4 ms;
  // big jumps (gates, envelope attacks) still go out at once.
  if (timerRunning) {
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
