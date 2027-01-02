// v3.28: this file runs 1250 times a second. The project is built for small code (-Os); -O2 makes the
// compiler choose the fastest code here.
#pragma GCC optimize("O2")
#include "voct.h"
#include "Hot.h"

#include <Preferences.h>
#include <SPI.h>
#include <atomic>
#include <esp_heap_caps.h>
#include <esp_rom_gpio.h>
#include <hal/dma_types.h>
#include <hal/gdma_ll.h>
#include <hal/lcd_ll.h>
#include <driver/periph_ctrl.h>
#include <esp_private/gdma.h>
#include <soc/gpio_sig_map.h>
#include <soc/lcd_cam_struct.h>

#include "dacstream.h"
#include "pins.h"

namespace voct {

static SPIClass bus(HSPI);
// The DAC bus is used by the control task (drift loop -> V/oct) and the 1 kHz modulation task
// (CV outs, MIDI pitch, LEDs). One lock, taken around every SPI frame.
// v3.24: while a jack is set to Samples, `streaming` is true and nobody uses SPI: the values
// below are picked up by the stream (see "audio" further down).
static SemaphoreHandle_t busMtx = nullptr;
static volatile bool streaming = false;
struct BusLock {
  BusLock() { xSemaphoreTake(busMtx, portMAX_DELAY); }
  ~BusLock() { xSemaphoreGive(busMtx); }
};
static volatile uint16_t voctCode[2] = {0, 0};  // the last code per DAC8562 channel
static volatile uint8_t ledMask = 0;
static bool bi = false;
static bool swap_ = true;  // V/oct pairing, see voct.h
// The DAC8562 channel (0 = A = J23, 1 = B = J22) for a V/oct channel (0 = with in L, 1 = with in R)
static int dacCh(int ch) { return swap_ ? 1 - ch : ch; }
// CV outs: code = a * volts + b (from the bring-up firmware's `cal` if it was run).
struct Cal {
  float a, b;
};
static Cal cvCal[8];
static volatile int16_t lastCode[8];
static float lastV[2] = {0, 0};
static float margin_ = voctcode::MARGIN;
static voctcode::Code lastWanted[2];  // v3.32: before limiting
// code = a * V + b on the 0..10 V scale. Nominal: DAC 0..5 V (16 bit), x2 on the analog board.
// If the bring-up firmware's `cal` was run, its V/oct A/B lines are used instead.
static float calA[2] = {65536.0f / 10.0f, 65536.0f / 10.0f}, calB[2] = {0, 0};

// The three functions below send one frame over SPI. Call them with the BusLock taken.
static void dac8562(uint8_t cmd, uint16_t data) {
  bus.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE1));
  digitalWrite(PIN_CS_DAC_VOCT, LOW);
  bus.transfer(cmd);
  bus.transfer16(data);
  digitalWrite(PIN_CS_DAC_VOCT, HIGH);
  bus.endTransaction();
}

static void sendCv(int i) {  // CV i (0..7 = CV1..CV8 on the panel): see cvChip() in dacstream.h
  const int cs = dacstream::cvChip(i) ? PIN_CS_DAC_LFO2 : PIN_CS_DAC_LFO1;
  bus.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE1));
  digitalWrite(cs, LOW);
  bus.transfer16(dacstream::dac124Frame(dacstream::cvChannel(i), lastCode[i]));
  digitalWrite(cs, HIGH);
  bus.endTransaction();
}

// TLC5916 mute LEDs. It has no chip select: every DAC frame also shifts through it, but its
// outputs only change on a pulse on LE. So shift our 8 bits and pulse LE in one locked step.
static void sendLeds() {
  bus.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
  bus.transfer(ledMask);  // OUT7 first ... OUT0 last (bit 0 = DS4 = mute LED 1)
  digitalWrite(PIN_TLC_LE, HIGH);
  delayMicroseconds(1);
  digitalWrite(PIN_TLC_LE, LOW);
  bus.endTransaction();
  digitalWrite(PIN_TLC_OE, LOW);  // outputs on (after the first valid latch)
}

// Write + update channel d of the V/oct DAC: now over SPI, or with the next slot of the stream
static void writeVoct(int d, uint16_t code) {
  voctCode[d] = code;
  BusLock lk;
  if (!streaming) dac8562(0x18 | d, code);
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
      for (int i = 0; i < 8; i++) cvCal[i] = cal[dacstream::cvJackIndex(i)];  // stored as J10..J17
    }
    p.end();
  }
  if (p.begin("drift", true)) {
    bi = p.getBool("bipolar", false);
    swap_ = p.getBool("vswap", true);
    margin_ = constrain(p.getFloat("margin", voctcode::MARGIN), 0.0f, 0.5f);
    p.end();
  }

  // 8 CV outs: 0 V.
  for (int i = 0; i < 8; i++) setCv(i, 0.0f);

  // Nobody else runs yet, so no BusLock needed here
  dac8562(0x28, 0x0001);  // reset
  delay(1);
  dac8562(0x20, 0x0003);  // power up A and B
  dac8562(0x38, 0x0001);  // internal 2.5 V reference on
  dac8562(0x02, 0x0000);  // gain 2 on both -> 0..5 V
  dac8562(0x30, 0x0003);  // LDAC inactive
  setVolts(0, 0);
  setVolts(1, 0);
}

// ---------------------------------------------------------------- audio on the V/oct jacks (v3.24)
// While a jack plays noise (a Noise module), the whole DAC bus is played by hardware (why and how the bytes
// look: dacstream.h). The LCD port sends a ring of 11 blocks x 16 samples = 8.8 ms from memory to
// the bus pins, round and round, without the processor. All we have to do is keep refilling the
// blocks that were sent. So a busy moment of up to ~8 ms is no problem, and a CV jump can no
// longer push a sample aside: both have their own place in every slot.
//
// The task "synth" (core 0, above the network task) does the refilling, once per millisecond.
namespace {
using namespace dacstream;
constexpr int BLOCK = 16, BLOCKS = 11;  // samples per block, blocks in the ring
constexpr int BLOCK_BYTES = BLOCK * SLOT_BYTES;
constexpr uint32_t RING_US = 1000000ull * BLOCK * BLOCKS / AUDIO_RATE;
static_assert(AUDIO_RATE == SLOT_RATE, "one sample per slot");
static_assert(BLOCK_BYTES <= DMA_DESCRIPTOR_BUFFER_MAX_SIZE_4B_ALIGNED, "one DMA descriptor per block");

struct Jack {
  volatile bool on = false;   // this jack plays samples
  volatile uint8_t dac = 0;   // DAC8562 channel (0 = A, 1 = B), after the pairing swap
};
Jack jacks[2];
// v3.39 the CV jack (0..7) that plays samples, -1 = none. One at a time: every slot has room for one.
volatile int cvAudio = -1;
AudioRender renderFn = nullptr;
TaskHandle_t synthTask = nullptr;
// One piece of internal RAM per block of BLOCK slots (3.2 KB, together 35 KB). Separate pieces:
// one of 35 KB in a row may not be left when the web server has been busy.
uint32_t *blockMem[BLOCKS] = {};
dma_descriptor_t *desc = nullptr;        // one per block, linked in a circle
gdma_channel_handle_t dmaChan = nullptr;
int dmaId = 0;
int nextBlock = 0;                       // the next block to fill
int16_t sentCv[8];                       // the codes the CV DACs got, as far as the ring is filled
int cvTurn = 0;
uint32_t startEof = 0;                   // the DMA's "last block sent" from before the start
volatile bool halted = false;            // a firmware update is coming: silence until the restart
volatile bool failed = false;            // the hardware did not start: no samples, CVs over SPI
volatile uint32_t underruns = 0, idleLate = 0, slotRate = 0;
volatile uint32_t worstGapUs = 0;         // the longest time between two refills
volatile uint32_t soundMs = 0;           // millis() of the last block with sound
const int STREAM_PINS[5] = {PIN_BUS_SCLK, PIN_BUS_MOSI, PIN_CS_DAC_VOCT, PIN_CS_DAC_LFO1, PIN_CS_DAC_LFO2};  // bit 0..4
}  // namespace

// -1..+1 -> DAC code. The middle of the wave is 5 V on the 0..10 V scale: 0 V at the jack when
// SW3 is at -5..+5 V (the switch subtracts 5 V after the DAC), +5 V when it is at 0..10 V.
static uint16_t audioCode(int dac, float x) {
  float c = calA[dac] * (5.0f + 5.0f * x) + calB[dac];
  return (uint16_t)(c < 0 ? 0 : c > 65535 ? 65535 : (int32_t)(c + 0.5f));
}

// The same for CV jack i: around the middle of its range (0 V, or 5 V on a 0..10 V jack), 12 bits
static uint16_t cvAudioCode(int i, float x) {
  const float c = cvCal[i].a * ((CV_BIPOLAR[i] ? 0.0f : 5.0f) + 5.0f * x) + cvCal[i].b;
  return (uint16_t)(c < 0 ? 0 : c > 4095 ? 4095 : (int32_t)(c + 0.5f));
}

static void HOT fillBlock(int k) {
  float x[3][BLOCK] = {};
  if (!halted && renderFn(x[0], x[1], x[2], BLOCK)) soundMs = millis() | 1;
  uint16_t code[2][BLOCK];
  for (int d = 0; d < 2; d++) {
    int from = -1;  // which jack plays samples on this DAC channel
    for (int ch = 0; ch < 2; ch++)
      if (jacks[ch].on && jacks[ch].dac == d) from = ch;
    for (int i = 0; i < BLOCK; i++) code[d][i] = from >= 0 ? audioCode(d, x[from][i]) : voctCode[d];
  }
  const int ca = cvAudio;
  uint32_t *w = blockMem[k];
  for (int i = 0; i < BLOCK; i++, w += SLOT_WORDS) {
    int cv = -1;  // the next CV output that has to change, if any
    for (int t = 0; t < 8 && cv < 0; t++) {
      cvTurn = (cvTurn + 1) & 7;
      if (cvTurn != ca && sentCv[cvTurn] != lastCode[cvTurn]) cv = cvTurn;
    }
    uint16_t frame = 0;
    if (cv >= 0) {
      sentCv[cv] = lastCode[cv];
      frame = dac124Frame(cvChannel(cv), sentCv[cv]);
    }
    putSlot(w, dac8562Frame(0, code[0][i]), dac8562Frame(1, code[1][i]), cv < 0 ? -1 : cvChip(cv), frame,
            ca < 0 ? -1 : cvChip(ca), ca < 0 ? 0 : dac124Frame(cvChannel(ca), cvAudioCode(ca, x[2][i])));
  }
}

// The block the DMA is sending now: the one after the last block it finished. -1 = not started yet
static int playingBlock() {
  uint32_t eof = gdma_ll_tx_get_eof_desc_addr(&GDMA, dmaId);
  if (eof == startEof) return -1;
  startEof = 0;
  int k = (int)((eof - (uint32_t)desc) / sizeof(dma_descriptor_t));
  return k >= 0 && k < BLOCKS ? (k + 1) % BLOCKS : -1;
}

static bool streamSetup() {  // once, at the first use: memory, the DMA channel, the LCD port
  bool ok = true;
  for (auto &m : blockMem) ok &= (m = (uint32_t *)heap_caps_malloc(BLOCK_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)) != nullptr;
  desc = (dma_descriptor_t *)heap_caps_calloc(BLOCKS, sizeof(dma_descriptor_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!ok || !desc) {  // give it back: the web page needs it
    for (auto &m : blockMem) heap_caps_free(m), m = nullptr;
    heap_caps_free(desc);
    desc = nullptr;
    return false;
  }
  for (int k = 0; k < BLOCKS; k++) {
    desc[k].dw0.size = desc[k].dw0.length = BLOCK_BYTES;
    desc[k].dw0.suc_eof = 1;  // so the DMA notes the address of every block it finishes
    desc[k].dw0.owner = DMA_DESCRIPTOR_BUFFER_OWNER_DMA;
    desc[k].buffer = blockMem[k];
    desc[k].next = &desc[(k + 1) % BLOCKS];
  }
  gdma_channel_alloc_config_t cfg = {};
  cfg.direction = GDMA_CHANNEL_DIRECTION_TX;
  if (gdma_new_channel(&cfg, &dmaChan) != ESP_OK) return false;
  gdma_trigger_t trig = {};
  trig.periph = GDMA_TRIG_PERIPH_LCD;
  trig.instance_id = SOC_GDMA_TRIG_PERIPH_LCD0;
  gdma_strategy_config_t strat = {};  // don't check or change the descriptors: they go round forever
  if (gdma_connect(dmaChan, trig) != ESP_OK || gdma_apply_strategy(dmaChan, &strat) != ESP_OK ||
      gdma_get_channel_id(dmaChan, &dmaId) != ESP_OK)
    return false;

  periph_module_enable(PERIPH_LCD_CAM_MODULE);
  periph_module_reset(PERIPH_LCD_CAM_MODULE);
  lcd_ll_enable_clock(&LCD_CAM, true);
  lcd_ll_select_clk_src(&LCD_CAM, LCD_CLK_SRC_PLL160M);
  lcd_ll_set_group_clock_coeff(&LCD_CAM, 20, 1, 0);  // 160 MHz / 20 = 8 MHz
  lcd_ll_set_pixel_clock_prescale(&LCD_CAM, 2);      // / 2 = 4 MHz = one byte
  static_assert(160000000 / 20 / 2 == BYTE_RATE, "clock dividers");
  lcd_ll_enable_rgb_mode(&LCD_CAM, false);
  lcd_ll_enable_rgb_yuv_convert(&LCD_CAM, false);
  lcd_ll_enable_auto_next_frame(&LCD_CAM, false);
  lcd_ll_set_data_width(&LCD_CAM, 8);
  lcd_ll_reverse_bit_order(&LCD_CAM, false);
  lcd_ll_swap_byte_order(&LCD_CAM, 8, false);
  lcd_ll_set_data_delay_ticks(&LCD_CAM, 0);
  lcd_ll_set_blank_cycles(&LCD_CAM, 0, 0);
  lcd_ll_set_phase_cycles(&LCD_CAM, 0, 1, 1);  // no command, 1 dummy byte, then data ...
  lcd_ll_enable_output_always_on(&LCD_CAM, true);  // ... for as long as we don't stop it
  return true;
}

static void streamStart() {
  BusLock lk;  // SPI is quiet from here
  for (int i = 0; i < 8; i++) sentCv[i] = lastCode[i];
  for (int k = 0; k < BLOCKS; k++) fillBlock(k);
  nextBlock = 0;  // the ring is full
  gdma_reset(dmaChan);
  lcd_ll_reset(&LCD_CAM);
  lcd_ll_fifo_reset(&LCD_CAM);
  startEof = gdma_ll_tx_get_eof_desc_addr(&GDMA, dmaId);
  gdma_start(dmaChan, (intptr_t)&desc[0]);
  delayMicroseconds(20);  // the DMA fills the port's little buffer first
  lcd_ll_start(&LCD_CAM);
  delayMicroseconds(20);
  // Now hand over the pins: clock and data first, the select lines last. A chip that is selected
  // halfway a frame gets too few bits and ignores it.
  for (int i = 0; i < 5; i++) esp_rom_gpio_connect_out_signal(STREAM_PINS[i], LCD_DATA_OUT0_IDX + i, false, false);
  streaming = true;
}

static void streamStop() {
  BusLock lk;
  if (!streaming) return;
  for (int i = 4; i >= 2; i--) {  // the select lines first: back to digitalWrite(), which holds them high
    digitalWrite(STREAM_PINS[i], HIGH);
    esp_rom_gpio_connect_out_signal(STREAM_PINS[i], SIG_GPIO_OUT_IDX, false, false);
  }
  spiAttachSCK(bus.bus(), PIN_BUS_SCLK);
  spiAttachMOSI(bus.bus(), PIN_BUS_MOSI);
  lcd_ll_stop(&LCD_CAM);
  gdma_stop(dmaChan);
  streaming = false;
  // what the stream had not sent yet
  for (int i = 0; i < 8; i++) sendCv(i);
  for (int d = 0; d < 2; d++) dac8562(0x18 | d, voctCode[d]);
  sendLeds();
}

const char *volatile busyWith = "", *volatile wasBusyWith = "";
volatile uint32_t wasBusyMs = 0;
static const char *volatile why = "";
const char *audioWhy() { return why; }
static volatile int loadNow = 0, loadPeak = 0;
int audioLoad() { return loadNow; }
int audioLoadPeak() { return streaming ? loadPeak : 0; }
static std::atomic<uint32_t> musicAt{0};  // millis(), 0 = never
void music() { musicAt.store(millis() | 1, std::memory_order_relaxed); }
uint32_t musicQuietMs() {
  const uint32_t at = musicAt.load(std::memory_order_relaxed);
  return at ? millis() - at : UINT32_MAX;
}
uint32_t audioQuietMs() { return streaming && soundMs ? millis() - soundMs : UINT32_MAX; }

static void synthLoop(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  // until audioOn() starts the stream
    uint32_t startUs = micros(), lastUs = startUs, rateUs = startUs, blocks = 0;
    uint32_t busyUs = 0, busyBlocks = 0;  // v3.28 the time that filling takes
    int peak = 0;
    bool moved = false;
    while (streaming) {
      const uint32_t now = micros();
      const int p = playingBlock();
      if (p < 0) {
        if (!moved && now - startUs > 50000) {  // 50 ms and not one block sent
          failed = true;
          streamStop();
          break;
        }
      } else {
        moved = true;
        if (now - lastUs > worstGapUs) worstGapUs = now - lastUs;
        if (now - lastUs > RING_US - 1000) {  // too late: the old blocks went out again
          if (audioQuietMs() < 100 + (now - lastUs) / 1000) {  // ... with sound in them
            underruns++;
            why = busyWith;
          } else idleLate++;  // ... silence: not heard
        }
        for (int n = blocksToFill(nextBlock, p, BLOCKS); n > 0; n--, blocks++) {
          const uint32_t t = micros();
          fillBlock(nextBlock);
          busyUs += micros() - t;
          if (++busyBlocks == 64) {  // 64 blocks are 51.2 ms of sound: 512 us = 1 %
            loadNow = busyUs / 512;
            if (loadNow > peak) peak = loadNow;
            busyUs = busyBlocks = 0;
          }
          nextBlock = (nextBlock + 1) % BLOCKS;
        }
        if (now - rateUs >= 1000000) {  // how many samples a second really go out
          slotRate = (uint32_t)((uint64_t)blocks * BLOCK * 1000000 / (now - rateUs));
          rateUs = now;
          blocks = 0;
          loadPeak = peak;
          peak = 0;
        }
      }
      lastUs = now;
      vTaskDelay(1);
    }
    slotRate = 0;
  }
}

void audioHalt() {
  halted = true;
  if (streaming) delay(20);  // the ring holds only silence now, and goes round by itself
}

void audioBegin(AudioRender fn) { renderFn = fn; }

static void centre(int ch) {  // the jack at rest: the middle of the wave
  jacks[ch].dac = dacCh(ch);
  writeVoct(jacks[ch].dac, audioCode(jacks[ch].dac, 0));
}

// Starts or stops the stream after a jack changed. Only called by the engine task.
static void audioUpdate() {
  const bool want = jacks[0].on || jacks[1].on || cvAudio >= 0;
  if (failed || want == streaming) return;
  if (!want) return streamStop();
  if (!synthTask) {
    if (!streamSetup() || xTaskCreatePinnedToCore(synthLoop, "synth", 4096, nullptr, 19, &synthTask, 0) != pdPASS) {
      failed = true;
      return;
    }
  }
  streamStart();
  xTaskNotifyGive(synthTask);
}
void audioCv(int i) {
  if (halted || !renderFn || i == cvAudio) return;
  const int was = cvAudio;
  cvAudio = i;
  if (was >= 0) sentCv[was] = -1;  // the jack gets its normal voltage again
  audioUpdate();
}
bool audioAny() { return jacks[0].on || jacks[1].on || cvAudio >= 0; }
void audioOn(int ch, bool on) {
  ch &= 1;
  if (halted || !renderFn || on == jacks[ch].on) return;
  if (on) centre(ch);
  jacks[ch].on = on;
  audioUpdate();
}
bool audioIsOn(int ch) { return jacks[ch & 1].on; }
uint32_t audioUnderruns() { return underruns; }
uint32_t audioIdleLate() { return idleLate; }
uint32_t audioWorstGapMs() { return worstGapUs / 1000; }
uint32_t audioRate() { return slotRate; }
bool audioFailed() { return failed; }

void setVolts(int ch, float v) {
  ch &= 1;
  lastWanted[ch] = codeFor(ch, v);  // look for clipping before anything is limited
  v = constrain(v, minVolts(), maxVolts());
  lastV[ch] = v;
  if (jacks[ch].on) return;  // the samples own this jack now
  writeVoct(dacCh(ch), codeFor(ch, v).code());
}
voctcode::Code codeFor(int ch, float v) {
  const int d = dacCh(ch & 1);  // the calibration belongs to the jack
  return voctcode::toCode(calA[d], calB[d], bi, v);
}
voctcode::Code lastCodeOf(int ch) { return lastWanted[ch & 1]; }
float margin() { return margin_; }
void setMargin(float v) {
  margin_ = constrain(v, 0.0f, 0.5f);
  Preferences p;
  if (p.begin("drift", false)) {
    p.putFloat("margin", margin_);
    p.end();
  }
}
float reachable(int ch, bool top) {
  const int d = dacCh(ch & 1);
  return voctcode::toVolts(calA[d], calB[d], bi, top ? 65535 : 0);
}

float volts(int ch) { return lastV[ch & 1]; }
float minVolts() { return voctcode::minVolts(bi); }
float maxVolts() { return voctcode::maxVolts(bi); }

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

// CV out i, 0..7 = CV1..CV8 as printed on the panel (v3.35.2)
void HOT setCv(int i, float v) {
  if (i < 0 || i > 7) return;
  v = constrain(v, cvMin(i), cvMax(i));
  long code = constrain(lroundf(cvCal[i].a * v + cvCal[i].b), 0L, 4095L);
  if (code == lastCode[i]) return;  // unchanged: save the bus time
  lastCode[i] = code;
  BusLock lk;
  if (!streaming) sendCv(i);  // else the stream sends it: all 8 can change within half a millisecond
}
float cvMin(int i) { return CV_BIPOLAR[i & 7] ? -5.0f : 0.0f; }
float cvMax(int i) { return CV_BIPOLAR[i & 7] ? 5.0f : 10.0f; }

void setLeds(uint8_t mask) {
  ledMask = mask;
  BusLock lk;
  if (!streaming) sendLeds();  // while samples are on the LEDs wait: their latch would fall in a frame
}

}  // namespace voct
