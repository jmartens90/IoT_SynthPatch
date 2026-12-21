#include "freq.h"

#include <Preferences.h>
#include <driver/i2s.h>

#include "pins.h"

namespace freq {

static constexpr i2s_port_t PORT = I2S_NUM_0;
static constexpr float ADC_FS_PEAK_V = 1.5f;  // PCM1808 full scale 3 Vpp at VCC = 5 V
static constexpr int CHUNK = 256;             // frames per i2s_read
static constexpr uint32_t GATE = SAMPLE_RATE; // 1 s gate (drift log)
static constexpr uint32_t FAST_GATE = SAMPLE_RATE / 4;  // 0.25 s gate (tuner screen)
static constexpr float MIN_PEAK = 0.002f;     // ~ -54 dBFS: below this = no signal

static float feGain = 1.0f;
static SemaphoreHandle_t mtx;
static Reading last[CHANNELS]{};
static Reading lastFast[CHANNELS]{};

// Everything below is only touched by the capture task.
struct Counter {
  uint64_t n = 0;          // sample index since start
  float xPrev = 0, yPrev = 0;  // DC blocker state
  float env = 0;           // decaying peak follower, sets the hysteresis
  bool armed = false;
  float prev = 0;
  double first = -1, lastCross = -1;
  uint32_t crossings = 0;
  uint32_t inGate = 0;
  float mn = 0, mx = 0;
  uint32_t gate = GATE;    // samples per reading
  Reading *out = nullptr;  // where the readings go
};
// Two counters per input: the 1 s one for the log and a 0.25 s one for the tuner screen.
// They see the same samples but have their own gates.
static Counter counters[CHANNELS], fastCounters[CHANNELS];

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

static inline void sample(int ch, Counter &c, float x) {
  // DC blocker: y[n] = x[n] - x[n-1] + R*y[n-1], corner ~8 Hz at 48 kHz
  float y = x - c.xPrev + 0.999f * c.yPrev;
  c.xPrev = x;
  c.yPrev = y;
  float a = fabsf(y);
  c.env = a > c.env ? a : c.env * 0.99995f;  // ~0.4 s decay
  if (y < c.mn) c.mn = y;
  if (y > c.mx) c.mx = y;

  float hyst = c.env * 0.25f;
  if (y < -hyst) c.armed = true;
  if (c.armed && c.prev < 0 && y >= 0) {
    double t = (double)(c.n - 1) + (double)(-c.prev / (y - c.prev));
    if (c.first < 0) c.first = t;
    c.lastCross = t;
    c.crossings++;
    c.armed = false;
  }
  c.prev = y;
  c.n++;

  if (++c.inGate >= c.gate) {
    bool ok = c.crossings >= 3 && (c.mx - c.mn) > 2 * MIN_PEAK && c.lastCross > c.first;
    float hz = ok ? (float)((c.crossings - 1) * (double)SAMPLE_RATE / (c.lastCross - c.first)) : 0;
    publish(ch, c, ok, hz);
    // Next gate starts at the last crossing of this one.
    c.first = c.lastCross;
    c.crossings = c.lastCross >= 0 ? 1 : 0;
    c.inGate = 0;
    c.mn = c.mx = 0;
  }
}

static void captureTask(void *) {
  static int32_t buf[CHUNK * 2];
  for (;;) {
    size_t got = 0;
    i2s_read(PORT, buf, sizeof(buf), &got, pdMS_TO_TICKS(100));
    int frames = got / (2 * sizeof(int32_t));
    for (int i = 0; i < frames; i++)  // interleaved: [L, R, L, R, ...]
      for (int ch = 0; ch < CHANNELS; ch++) {
        float x = (float)buf[2 * i + ch] / 2147483648.0f;
        sample(ch, counters[ch], x);
        sample(ch, fastCounters[ch], x);
      }
  }
}

bool begin() {
  mtx = xSemaphoreCreateMutex();
  for (int ch = 0; ch < CHANNELS; ch++) {
    counters[ch].out = last;
    fastCounters[ch].out = lastFast;
    fastCounters[ch].gate = FAST_GATE;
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
  if (i2s_driver_install(PORT, &cfg, 0, nullptr) != ESP_OK) return false;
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
