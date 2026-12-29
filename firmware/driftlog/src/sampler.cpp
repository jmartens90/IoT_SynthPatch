// v3.28: this file runs 1250 times a second. The project is built for small code (-Os); -O2 makes the
// compiler choose the fastest code here.
#pragma GCC optimize("O2")
#include "sampler.h"

#include <SD.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <atomic>

#include "datalog.h"
#include "patchio.h"
#include "samplemix.h"
#include "tftbus.h"
#include "voct.h"

namespace sampler {

static_assert(RATE == voct::AUDIO_RATE, "samples are stored at the rate they are played");
static_assert(Mixer::outMask(2) == patch::padOutMask(2) && Mixer::outMask(3) == patch::padOutMask(3) &&
              Mixer::outMask(6) == patch::padOutMask(6), "the same order of outs");
static_assert(Mixer::VOICES == patch::NUM_PADS, "one voice per pad");

static const char *DIR = "/samples";
static const char *TMP = "/samples/upload.tmp";
static constexpr size_t KEEP_FREE = 200 * 1024;  // PSRAM left for the screen and the web pages

// A file in PSRAM. Two pads with the same file share one of these.
struct Loaded {
  char name[patch::SAMPLE_NAME_MAX] = "";  // "" = this place is free
  int16_t *data = nullptr;                 // null = could not be loaded, see `state`
  uint32_t len = 0;
  const char *state = "";
};

static SemaphoreHandle_t mtx = nullptr;  // guards everything below. Only ever held for a moment:
static Loaded loaded[patch::NUM_PADS];   // reading a file happens outside it
static patch::SampleCfg pads[patch::NUM_PADS];
static patch::PadFxCfg padFx[patch::NUM_PADS];
static patch::DistCfg dist;               // v3.39 the distortion block
static std::atomic<float> distIn{0};      // what its input adds to the drive
static std::atomic<float> inputs[patch::NUM_PADS][patch::PAD_INS];
static Mixer mixer;
static std::atomic<uint32_t> fired{0};   // bit n = pad n must start
static std::atomic<float> velocity[patch::NUM_PADS];
static std::atomic<uint8_t> playMask{0};
struct HissSet {  // what the engine asks for, per out
  std::atomic<uint8_t> type{0};
  std::atomic<float> level{0}, offset{0};
};
static HissSet hissSet[3];
static noise::Hiss hisses[3];  // only used by render()
static volatile int limitNow = patch::NUM_PADS;  // pads that may sound together now
static std::atomic<bool> changed{true};  // the pads changed: loop() has to look
static WebServer *srv = nullptr;

struct Lock {
  Lock() { xSemaphoreTake(mtx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(mtx); }
};

static String pathOf(const char *name) { return String(DIR) + "/" + name + ".wav"; }

// ---------------------------------------------------------------- playing
void configure(const patch::SampleCfg *p, const patch::PadFxCfg *fx, const patch::DistCfg &d) {
  if (!mtx) return;
  Lock lk;
  dist = d;
  memcpy(padFx, fx, sizeof(padFx));
  if (!memcmp(pads, p, sizeof(pads))) return;
  memcpy(pads, p, sizeof(pads));
  changed = true;
}

void trigger(int pad, float vel) {
  if (pad < 0 || pad >= patch::NUM_PADS) return;
  if (!voct::audioAny()) return;  // no jack plays samples
  velocity[pad] = vel;
  fired |= 1u << pad;
}

void hiss(int out, noise::Type type, float level, float offset) {
  hissSet[out].type = (uint8_t)type;
  hissSet[out].level = level;
  hissSet[out].offset = offset;
}
void modulateDrive(float v) { distIn = v; }
void modulate(int pad, const float *in) {
  for (int k = 0; k < patch::PAD_INS; k++) inputs[pad][k] = in[k];
}

// The sliders of a pad + what its inputs add
static Fx fxOf(int i) {
  const patch::PadFxCfg &c = padFx[i];
  auto lim = [](float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; };
  Fx f;
  f.semis = lim(pads[i].semis + inputs[i][patch::PAD_IN_PITCH], -48, 48);
  f.stretch = c.stretch;
  f.decay = c.decay;
  if (float m = inputs[i][patch::PAD_IN_STRETCH]) f.stretch *= exp2f(lim(m, -4, 4));  // 1 = twice as long
  if (float m = inputs[i][patch::PAD_IN_DECAY]) f.decay *= exp2f(lim(m, -10, 10));
  f.stretch = lim(f.stretch, 0.25f, 4);
  f.decay = lim(f.decay, 5, WHOLE);
  f.attack = c.attack;
  f.drive = lim(c.drive + inputs[i][patch::PAD_IN_DRIVE], 0, 1);
  f.keep = c.keep;
  return f;
}

HOT bool render(float *a, float *b, float *cv, int n) {
  Lock lk;
  uint32_t f = fired.exchange(0);
  for (int i = 0; f; i++, f >>= 1) {
    if (!(f & 1)) continue;
    if (pads[i].out == patch::PAD_OUT_NONE && !(dist.on && dist.pads >> i & 1)) continue;
    for (const Loaded &s : loaded)
      if (s.data && !strcmp(s.name, pads[i].file))
        mixer.trigger(i, s.data, s.len, pads[i].level * velocity[i], fxOf(i), pads[i].out);
  }
  // v3.28 protection: when mixing gets close to all the time there is, fewer pads may sound together
  // (the softest one fades out), because a late refill is a crackle in everything.
  static int calm = 0;
  if (++calm >= 64) {  // every 51 ms, as often as audioLoad() is measured
    calm = 0;
    const int load = voct::audioLoad(), now = __builtin_popcount(mixer.playing());
    if (load > 70) mixer.setLimit(now > 3 ? now - 1 : 2);
    else if (load < 50 && mixer.limit() < patch::NUM_PADS) mixer.setLimit(mixer.limit() + 1);
    limitNow = mixer.limit();
  }
  // Pads that sound follow their sliders and inputs, one of them per block: every pad 150 x a second
  static int turn = 0;
  turn = (turn + 1) % patch::NUM_PADS;
  if (mixer.playing() >> turn & 1) mixer.change(turn, fxOf(turn));
  mixer.setDistortion(dist.on ? dist.pads : 0, dist.out, {(distort::Type)dist.type, dist.drive + distIn, dist.mix, dist.level});
  bool any = mixer.render(a, b, cv, n);
  // Noise is not counted as sound (`any`): it can go on for hours, and the settings and the log only go
  // to the flash in a silence. If that makes a refill late, a bit of noise is repeated: hard to hear.
  float *const to[3] = {a, b, cv};
  for (int k = 0; k < 3; k++) {
    const float level = hissSet[k].level, offset = hissSet[k].offset;
    if (level != 0 || offset != 0 || !hisses[k].silent()) hisses[k].add((noise::Type)(uint8_t)hissSet[k].type, level, offset, to[k], n);
  }
  playMask = mixer.playing();
  return any;
}

uint8_t playing() { return playMask; }
int limit() { return limitNow; }

// ---------------------------------------------------------------- loading
// Card -> PSRAM, 4 KB at a time: the screen shares the card's bus and gets its turn in between.
static void readFile(Loaded &s) {
  voct::Busy busy("load a sample");
  s.state = "not on the card";
  if (!datalog::sdPresent()) {
    s.state = "no SD card";
    return;
  }
  constexpr size_t CHUNK = 4096;
  std::vector<uint8_t> buf(CHUNK);
  File f;
  size_t got = 0;
  {
    tftbus::Lock lk;
    if (!SD.exists(pathOf(s.name))) return;
    f = SD.open(pathOf(s.name), FILE_READ);
    if (!f) return;
    got = f.read(buf.data(), CHUNK);
  }
  auto close = [&] {
    tftbus::Lock lk;
    f.close();
  };
  WavInfo w;
  if (!parseWav(buf.data(), got, w)) {
    s.state = "not a WAV file it can read";
    return close();
  }
  const uint32_t fb = w.frameBytes();
  uint64_t want = (uint64_t)(w.dataLen / fb) * RATE / w.rate + 2;
  const uint32_t room = want > MAX_LEN ? MAX_LEN : (uint32_t)want;
  if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > KEEP_FREE + room * 2)
    s.data = (int16_t *)heap_caps_malloc(room * 2, MALLOC_CAP_SPIRAM);
  if (!s.data) {
    s.state = "memory full";
    return close();
  }
  Resampler rs(w.rate);
  uint32_t left = w.dataLen;
  size_t from = w.dataAt, have = got > w.dataAt ? got - w.dataAt : 0;  // sound already in the buffer
  if (have) memmove(buf.data(), buf.data() + from, have);
  else {
    tftbus::Lock lk;
    f.seek(from);
  }
  while (left >= fb && s.len < room) {
    if (have < fb) {
      tftbus::Lock lk;
      int n = f.read(buf.data() + have, CHUNK - have);
      if (n <= 0) break;  // the file is shorter than its header says
      have += n;
    }
    size_t use = std::min<size_t>(have, left) / fb * fb;
    if (!use) continue;  // only part of a frame so far
    for (size_t i = 0; i < use; i += fb)
      rs.put(frameToMono(buf.data() + i, w), [&](float x) {
        if (s.len < room) s.data[s.len++] = toInt16(x);
      });
    left -= use;
    have -= use;
    memmove(buf.data(), buf.data() + use, have);  // the start of a frame that was cut in two
  }
  close();
  // A file longer than 4 s is cut there: fade the last 10 ms, so it doesn't click
  if (want > MAX_LEN)
    for (uint32_t i = 0; i < RATE / 100 && i < s.len; i++) s.data[s.len - 1 - i] = s.data[s.len - 1 - i] * (int)i / (int)(RATE / 100);
  s.state = "ok";
}

static void drop(Loaded &s) {  // take it away from the mixer first, then free the memory
  int16_t *old;
  {
    Lock lk;
    old = s.data;
    if (old) mixer.forget(old);
    s = Loaded{};
  }
  heap_caps_free(old);
}

void loop() {
  if (!mtx || !changed.exchange(false)) return;
  patch::SampleCfg want[patch::NUM_PADS];
  {
    Lock lk;
    memcpy(want, pads, sizeof(want));
  }
  for (Loaded &s : loaded) {  // not in this patch any more
    bool used = false;
    for (const auto &p : want) used |= s.name[0] && !strcmp(p.file, s.name);
    if (s.name[0] && !used) drop(s);
  }
  for (const auto &p : want) {
    if (!p.file[0]) continue;
    Loaded *place = nullptr;
    bool have = false;
    for (Loaded &s : loaded) {
      if (!strcmp(s.name, p.file)) have = true;
      else if (!s.name[0] && !place) place = &s;
    }
    if (have || !place) continue;
    Loaded s;
    strlcpy(s.name, p.file, sizeof(s.name));
    readFile(s);
    Lock lk;
    *place = s;  // from here the pads can play it
  }
}

// ---------------------------------------------------------------- files and the web API
static std::vector<std::pair<std::string, uint32_t>> listFiles() {
  voct::Busy busy("list of samples");
  std::vector<std::pair<std::string, uint32_t>> out;
  if (!datalog::sdPresent()) return out;
  tftbus::Lock lk;
  File d = SD.open(DIR);
  if (!d || !d.isDirectory()) return out;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    std::string n = f.name();
    n = n.substr(n.rfind('/') + 1);  // npos + 1 = 0: the whole name
    if (f.isDirectory() || n.size() < 5 || strcasecmp(n.c_str() + n.size() - 4, ".wav")) continue;
    n.resize(n.size() - 4);
    // only names that a patch can hold (a card filled on a PC may have others)
    if (n.size() < patch::SAMPLE_NAME_MAX && patchio::cleanName(n) == n) out.push_back({n, (uint32_t)f.size()});
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::vector<std::string> files() {
  std::vector<std::string> out;
  for (auto &f : listFiles()) out.push_back(f.first);
  return out;
}

static std::string nameArg() {
  std::string n = patchio::cleanName(srv->arg("name").c_str());
  if (n.size() >= patch::SAMPLE_NAME_MAX) n = patchio::cleanName(n.substr(0, patch::SAMPLE_NAME_MAX - 1));
  return n;
}

static void sendList() {
  loop();  // so a pad that was just changed shows its result at once
  String j = "{\"sd\":" + String(datalog::sdPresent() ? "true" : "false") +
             ",\"free_kb\":" + String((uint32_t)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024)) + ",\"files\":[";
  bool first = true;
  for (const auto &f : listFiles()) {
    j += String(first ? "" : ",") + "{\"name\":\"" + f.first.c_str() + "\",\"bytes\":" + String(f.second) + "}";
    first = false;
  }
  j += "],\"pads\":[";
  {
    Lock lk;
    for (int i = 0; i < patch::NUM_PADS; i++) {
      const char *st = "";
      for (const Loaded &s : loaded)
        if (s.name[0] && !strcmp(s.name, pads[i].file)) st = s.state;
      j += String(i ? "," : "") + "\"" + st + "\"";
    }
  }
  srv->send(200, "application/json", j + "]}");
}

static void forgetFile(const std::string &name) {  // the file changed: read it again if a pad uses it
  for (Loaded &s : loaded)
    if (name == s.name) drop(s);
  changed = true;
}

// The upload comes in pieces of ~1.4 KB. It goes to a temporary file first, so a broken upload
// never replaces a good sample.
static File upFile;
static const char *upError = nullptr;

static void uploadPiece() {
  HTTPUpload &u = srv->upload();
  if (u.status == UPLOAD_FILE_START) {
    upError = !datalog::sdPresent() ? "no SD card in the module" : nameArg().empty() ? "give a name" : nullptr;
    if (upError) return;
    tftbus::Lock lk;
    SD.mkdir(DIR);
    upFile = SD.open(TMP, FILE_WRITE);
    if (!upFile) upError = "could not write to the card";
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (upError || !upFile) return;
    tftbus::Lock lk;
    if (upFile.write(u.buf, u.currentSize) != u.currentSize) upError = "the card is full";
  } else {  // the end, or the connection was lost
    if (u.status == UPLOAD_FILE_ABORTED) upError = "upload stopped";
    tftbus::Lock lk;
    if (upFile) upFile.close();
  }
}

static void uploadDone() {
  std::string name = nameArg();
  if (!upError) {
    tftbus::Lock lk;
    uint8_t head[512];
    WavInfo w;
    File f = SD.open(TMP, FILE_READ);
    size_t n = f ? f.read(head, sizeof(head)) : 0;
    if (f) f.close();
    if (!parseWav(head, n, w)) upError = "that is not a WAV file it can read";
    else {
      SD.remove(pathOf(name.c_str()));
      if (!SD.rename(TMP, pathOf(name.c_str()))) upError = "could not write to the card";
    }
  }
  if (upError) {
    srv->send(400, "text/plain", upError);
    return;
  }
  forgetFile(name);
  srv->send(200, "text/plain", name.c_str());
}

static void deleteFile() {
  std::string name = nameArg();
  if (name.empty() || !datalog::sdPresent()) return srv->send(400, "text/plain", "no such sample");
  {
    tftbus::Lock lk;
    SD.remove(pathOf(name.c_str()));
  }
  forgetFile(name);
  srv->send(200, "text/plain", "ok");
}

void begin() {
  mtx = xSemaphoreCreateMutex();
  voct::audioBegin(render);
}

void addRoutes(WebServer &server) {
  srv = &server;
  server.on("/api/samples", HTTP_GET, sendList);
  server.on("/api/samples/upload", HTTP_POST, uploadDone, uploadPiece);
  server.on("/api/samples/delete", HTTP_POST, deleteFile);
  server.on("/api/samples/play", HTTP_POST, [] {
    int p = srv->arg("pad").toInt();
    if (p < 1 || p > patch::NUM_PADS) return srv->send(400, "text/plain", "pad = 1..8");
    trigger(p - 1, 1.0f);
    srv->send(200, "text/plain", "ok");
  });
}

}  // namespace sampler
