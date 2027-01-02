#include "freq.h"

#include <Preferences.h>
#include <driver/i2s.h>
#include <esp_timer.h>

#include <algorithm>

#include "pins.h"
#include "psram_alloc.h"
#include "voct.h"

namespace freq {

static constexpr i2s_port_t PORT = I2S_NUM_0;
static constexpr float ADC_FS_PEAK_V = 1.5f;  // PCM1808 full scale 3 Vpp at VCC = 5 V
static constexpr int CHUNK = 256;             // frames per i2s_read
static constexpr uint32_t GATE = SAMPLE_RATE; // 1 s gate (drift log)
static constexpr uint32_t FAST_GATE = SAMPLE_RATE / 4;  // 0.25 s gate (tuner screen)
static constexpr uint32_t QUICK_GATE = SAMPLE_RATE / 20; // 50 ms gate (pitch quantizer)
static constexpr float MIN_PEAK = 0.002f;     // ~ -54 dBFS: below this = no signal

static float feGain = 1.0f;
static SemaphoreHandle_t mtx;
static Reading last[CHANNELS]{};
static Reading lastFast[CHANNELS]{};
static Reading lastQuick[CHANNELS]{};

// Everything below is only touched by the capture task.
//
// How a frequency is found (v3, robust for sine / triangle / saw, not only square):
//  1. DC blocker, then a low-pass (two 1-pole filters at ~6 kHz) so clicks and digital noise
//     can't make extra zero crossings.
//  2. Schmitt trigger: a rising zero crossing only counts after the signal went below -35 % of
//     its recent peak. Every counted crossing gets a sub-sample time stamp.
//  3. The time between crossings = one period. The last 1024 periods are kept.
//  4. At the end of a gate: are the periods about the same? Then f = 1 / average period.
//     If not, maybe the wave crosses zero twice per cycle (strong harmonics): then sums of
//     2 or 3 neighbouring periods are tried. Periods that don't fit (a click, a missed edge)
//     are left out instead of spoiling the average.
static constexpr int MAXP = 1024;
struct Counter {
  uint64_t n = 0;              // sample index since start
  float xPrev = 0, yPrev = 0;  // DC blocker state
  float lp1 = 0, lp2 = 0;      // low-pass state
  float env = 0;               // decaying peak follower, sets the hysteresis
  bool armed = false;
  float prev = 0;
  double lastCross = -1;
  float *periods = nullptr;    // ring buffer of MAXP periods in samples, in the PSRAM (begin())
  int head = 0, nPer = 0;      // write position, how many valid (max MAXP)
  uint32_t inGate = 0;
  float mn = 0, mx = 0;
  uint32_t gate = GATE;        // samples per reading
  Reading *out = nullptr;      // where the readings go
};
// Three counters per input: 1 s for the log, 0.25 s for the tuner screen and 50 ms for the
// quantizer. They see the same samples but have their own gates.
static Counter counters[CHANNELS], fastCounters[CHANNELS], quickCounters[CHANNELS];

static void publish(int ch, const Counter &c, bool valid, float hz) {
  Reading r;
  r.valid = valid;
  r.hz = valid ? hz : 0;
  float pp = c.mx - c.mn;
  r.vpp = pp * ADC_FS_PEAK_V / feGain;
  r.dbfs = pp > 1e-7f ? 20.0f * log10f(pp / 2.0f) : -150.0f;
  xSemaphoreTake(mtx, portMAX_DELAY);
  r.seq = c.out[ch].seq + 1;
  c.out[ch] = r;
  xSemaphoreGive(mtx);
}

// Step 4: from the periods of this gate to one frequency. Returns 0 if they make no sense.
static float analyse(const Counter &c) {
  struct Work { float seq[MAXP], tmp[MAXP]; };
  static Work &w = inPsram<Work>();  // too big for the task's stack, and internal RAM is scarce
  float *const seq = w.seq, *const tmp = w.tmp;
  int n = c.nPer;
  if (n < 3) return 0;
  for (int i = 0; i < n; i++) seq[i] = c.periods[(c.head - n + i + MAXP) % MAXP];  // oldest first
  // k = 1: one crossing per cycle (the normal case). Noise moves each crossing a little, so
  // periods within 25 % of the median count, and 85 % of them must. The average is still exact:
  // the periods follow each other, so their sum is just "last crossing - first crossing".
  // A click that splits a period makes two short pieces, which are left out.
  // k = 2, 3: the wave crosses zero 2 or 3 times per cycle (strong harmonics): then the sums of
  // k neighbouring periods are the cycles, and those must agree within 5 %.
  for (int k = 1; k <= 3; k++) {
    int m = n - k + 1;
    if (m < 2) break;
    for (int i = 0; i < m; i++) {
      float s = 0;
      for (int j = 0; j < k; j++) s += seq[i + j];
      tmp[i] = s;
    }
    std::nth_element(tmp, tmp + m / 2, tmp + m);  // median, without sorting everything
    float med = tmp[m / 2];
    float tol = k == 1 ? 0.25f : 0.05f;
    float need = k == 1 ? 0.85f : 0.75f;
    double sum = 0;
    int ok = 0;
    for (int i = 0; i < m; i++) {
      float s = 0;
      for (int j = 0; j < k; j++) s += seq[i + j];
      if (fabsf(s - med) < tol * med) {
        sum += s;
        ok++;
      }
    }
    if (ok < 2 || ok < need * m) continue;  // doesn't fit: try k + 1
    return (float)(SAMPLE_RATE * ok / sum);
  }
  return 0;
}

static inline void sample(int ch, Counter &c, float x) {
  // DC blocker: y[n] = x[n] - x[n-1] + R*y[n-1], corner ~8 Hz at 48 kHz
  float y = x - c.xPrev + 0.999f * c.yPrev;
  c.xPrev = x;
  c.yPrev = y;
  if (y < c.mn) c.mn = y;  // level is measured before the low-pass
  if (y > c.mx) c.mx = y;
  // Low-pass ~6 kHz, twice (a = 1 - e^(-2 pi 6000 / 48000)). Delays every crossing by the same
  // amount, so periods don't change.
  c.lp1 += 0.544f * (y - c.lp1);
  c.lp2 += 0.544f * (c.lp1 - c.lp2);
  y = c.lp2;
  float a = fabsf(y);
  c.env = a > c.env ? a : c.env * 0.99995f;  // ~0.4 s decay

  float hyst = c.env * 0.35f;
  if (y < -hyst) c.armed = true;
  if (c.armed && c.prev < 0 && y >= 0) {
    double t = (double)(c.n - 1) + (double)(-c.prev / (y - c.prev));
    if (c.lastCross >= 0) {
      double p = t - c.lastCross;
      if (p < c.gate) {  // longer gaps (signal was gone) are not a period
        c.periods[c.head] = (float)p;
        c.head = (c.head + 1) % MAXP;
        if (c.nPer < MAXP) c.nPer++;
      }
    }
    c.lastCross = t;
    c.armed = false;
  }
  c.prev = y;
  c.n++;

  if (++c.inGate >= c.gate) {
    float hz = (c.mx - c.mn) > 2 * MIN_PEAK ? analyse(c) : 0;
    publish(ch, c, hz > 0, hz);
    c.nPer = 0;  // the next gate uses only its own periods
    c.inGate = 0;
    c.mn = c.mx = 0;
  }
}

// ---- v3.48 the tone meter. toneStart() only leaves a request: the meter belongs to the capture task
static constexpr int TONE_ROOM = 16;  // points: 0.4 s, and they are fetched every 5 ms
struct Tone {
  tonemeter::Meter meter;               // capture task only
  bool ask = false;                // the rest is guarded by mtx
  double hz = 0;                   // 0 = off
  tonemeter::Point points[TONE_ROOM];
  int n = 0;
};
static Tone tones[CHANNELS];
static volatile bool toneAsk = false;

void toneStart(int ch, double hz) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  Tone &t = tones[ch & 1];
  t.hz = hz, t.ask = true, t.n = 0;
  toneAsk = true;
  xSemaphoreGive(mtx);
}
void toneStop() {
  for (int ch = 0; ch < CHANNELS; ch++) toneStart(ch, 0);
}
int tonePoints(int ch, tonemeter::Point *out, int max) {
  Tone &t = tones[ch & 1];
  if (!t.n) return 0;
  xSemaphoreTake(mtx, portMAX_DELAY);
  const int n = std::min(t.n, max);
  std::copy(t.points, t.points + n, out);
  std::copy(t.points + n, t.points + t.n, t.points);
  t.n -= n;
  xSemaphoreGive(mtx);
  return n;
}
static void toneRequests() {
  xSemaphoreTake(mtx, portMAX_DELAY);
  toneAsk = false;
  for (Tone &t : tones) {
    if (!t.ask) continue;
    t.ask = false;
    if (t.hz > 0) t.meter.start(t.hz, SAMPLE_RATE);
    else t.meter.stop();
  }
  xSemaphoreGive(mtx);
}
static void tonePoint(Tone &t, const tonemeter::Point &p) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  if (!t.ask && t.n < TONE_ROOM) t.points[t.n++] = p;  // ask: this is still the note before
  xSemaphoreGive(mtx);
}

static QueueHandle_t events;       // the driver tells here: a block came in, or one was thrown away
static QueueHandle_t problems;     // from the capture task to the log
static rxhealth::Watch watch;      // capture task only
static rxhealth::Report shown;     // the copy for the others, guarded by mtx
static volatile uint32_t stackLeft = 0;

static void captureTask(void *) {
  static int32_t buf[CHUNK * 2];
  uint32_t windows = 0;
  for (;;) {
    size_t got = 0;
    const esp_err_t err = i2s_read(PORT, buf, sizeof(buf), &got, pdMS_TO_TICKS(100));
    int frames = got / (2 * sizeof(int32_t));
    const int64_t beganUs = esp_timer_get_time();
    bool hole;
    {
      int made = 0, lost = 0;
      i2s_event_t e;
      while (events && xQueueReceive(events, &e, 0) == pdTRUE) made += e.type == I2S_EVENT_RX_DONE, lost += e.type == I2S_EVENT_RX_Q_OVF;
      bool flat = frames > 1;  // a working ADC always has some noise in its lowest bits
      for (int i = 1; i < frames && flat; i++) flat = buf[2 * i] == buf[0] && buf[2 * i + 1] == buf[1];
      hole = watch.block(beganUs, frames, err != ESP_OK || !got, flat, made, lost);
      watch.blame(voct::blame());
      rxhealth::Event p;
      if (watch.event(p) && problems) xQueueSend(problems, &p, 0);
    }
    if (toneAsk) toneRequests();
    // Samples are gone (the flash was being written, mostly). The phase then jumps, so the tone meter begins again.
    // v3.72.4 also after a short pause: one of 11 to 38 ms can lose blocks too, and nobody saw that
    if (hole)
      for (Tone &t : tones)
        if (t.meter.on()) t.meter.start(t.meter.hz(), SAMPLE_RATE);
    for (int ch = 0; ch < CHANNELS; ch++) {
      tonemeter::Point p;
      if (tones[ch].meter.on())
        for (int i = 0; i < frames; i++)
          if (tones[ch].meter.add((float)buf[2 * i + ch] / 2147483648.0f, p)) tonePoint(tones[ch], p);
    }
    for (int i = 0; i < frames; i++)  // interleaved: [L, R, L, R, ...]
      for (int ch = 0; ch < CHANNELS; ch++) {
        float x = (float)buf[2 * i + ch] / 2147483648.0f;
        sample(ch, counters[ch], x);
        sample(ch, fastCounters[ch], x);
        sample(ch, quickCounters[ch], x);
      }
    watch.worked((uint32_t)(esp_timer_get_time() - beganUs));
    if (watch.report().windows != windows) {  // every 2 seconds
      windows = watch.report().windows;
      stackLeft = uxTaskGetStackHighWaterMark(nullptr);
      xSemaphoreTake(mtx, portMAX_DELAY);
      shown = watch.report();
      xSemaphoreGive(mtx);
    }
  }
}

bool begin() {
  mtx = xSemaphoreCreateMutex();
  problems = xQueueCreate(12, sizeof(rxhealth::Event));
  // v3.59.1: six rings of 4 KB. They are written once per period, so the slower PSRAM is fine
  struct Rings { float ring[3 * CHANNELS][MAXP]; };
  Rings &r = inPsram<Rings>();
  for (int ch = 0; ch < CHANNELS; ch++) {
    counters[ch].periods = r.ring[3 * ch];
    fastCounters[ch].periods = r.ring[3 * ch + 1];
    quickCounters[ch].periods = r.ring[3 * ch + 2];
    counters[ch].out = last;
    fastCounters[ch].out = lastFast;
    fastCounters[ch].gate = FAST_GATE;
    quickCounters[ch].out = lastQuick;
    quickCounters[ch].gate = QUICK_GATE;
  }
  Preferences p;
  if (p.begin("adc", true)) {  // same key as the bring-up firmware
    feGain = p.getFloat("gain", 1.0f);
    p.end();
  }
  i2s_config_t cfg = {};
  cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX);
  cfg.sample_rate = SAMPLE_RATE;
  cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT;  // BCK = 64 fs
  cfg.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
  cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  cfg.dma_buf_count = 8;
  cfg.dma_buf_len = CHUNK;
  cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;  // SCKI 12.288 MHz
  if (i2s_driver_install(PORT, &cfg, 32, &events) != ESP_OK) return false;
  i2s_pin_config_t pins = {};
  pins.mck_io_num = PIN_I2S_MCLK;
  pins.bck_io_num = PIN_I2S_BCK;
  pins.ws_io_num = PIN_I2S_LRCK;
  pins.data_out_num = I2S_PIN_NO_CHANGE;
  pins.data_in_num = PIN_I2S_DIN;
  if (i2s_set_pin(PORT, &pins) != ESP_OK) return false;
  // Core 0 next to WiFi, priority above the Arduino loop so no samples are dropped.
  xTaskCreatePinnedToCore(captureTask, "freq", 4096, nullptr, 5, nullptr, 0);
  return true;
}

bool nextProblem(rxhealth::Event &e) { return problems && xQueueReceive(problems, &e, 0) == pdTRUE; }

rxhealth::Report health() {
  xSemaphoreTake(mtx, portMAX_DELAY);
  const rxhealth::Report r = shown;
  xSemaphoreGive(mtx);
  return r;
}
uint32_t stackFree() { return stackLeft; }

Reading latest(int ch) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  Reading r = last[ch & 1];
  xSemaphoreGive(mtx);
  return r;
}

Reading latestFast(int ch) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  Reading r = lastFast[ch & 1];
  xSemaphoreGive(mtx);
  return r;
}

Reading latestQuick(int ch) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  Reading r = lastQuick[ch & 1];
  xSemaphoreGive(mtx);
  return r;
}

void setFrontEndGain(float g) {
  if (g <= 0) return;
  feGain = g;
  Preferences p;
  if (p.begin("adc", false)) {
    p.putFloat("gain", g);
    p.end();
  }
}
float frontEndGain() { return feGain; }

}  // namespace freq
