#include "blelink.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <nvs.h>

#include <deque>
#include <mutex>

#include "bleproto.h"
#include "psram_alloc.h"

// Any UUID works, as long as the app uses the same ones (app/src/BleLink.h)
static const char *SERVICE_UUID = "6e5a0001-5b1d-4c2a-9e43-53594e544850";
static const char *RX_UUID = "6e5a0002-5b1d-4c2a-9e43-53594e544850";  // app -> module
static const char *TX_UUID = "6e5a0003-5b1d-4c2a-9e43-53594e544850";  // module -> app
static const char *SECRET_UUID = "6e5a0004-5b1d-4c2a-9e43-53594e544850";  // app -> module, encrypted (v3.54)

namespace blelink {

using Bytes = std::vector<char, PsramAllocator<char>>;

static constexpr size_t NEEDS_RAM = 80 * 1024;     // free internal RAM before the start: Bluetooth itself + a reserve for WiFi
static constexpr size_t MAX_ANSWER = 96 * 1024;
static constexpr uint32_t PROVEN_MS = 20000;

static State st = State::Off;
static std::mutex mtx;                    // guards the queue: NimBLE's task fills it, ours empties it
struct Question {
  std::string line;
  bool secret;  // it came over the encrypted way
};
static std::deque<Question> questions;
static bleproto::LineReader reader, secretReader;
static bleproto::Lock door;
static TaskHandle_t worker = nullptr;
static NimBLECharacteristic *tx = nullptr;
static volatile uint16_t conn = 0, mtu = 23;
static volatile bool connected = false;
static volatile uint32_t session = 0;     // counts connections: an answer for the previous phone is thrown away
static std::string pin;

// ---------------------------------------------------------------- settings (NVS namespace "ble")
// With the plain NVS functions, because the first question comes before Arduino has started.
static uint32_t nvsGet(const char *key, uint32_t def) {
  nvs_handle_t h;
  uint32_t v = def;
  if (nvs_open("ble", NVS_READONLY, &h) == ESP_OK) {
    if (nvs_get_u32(h, key, &v) != ESP_OK) v = def;
    nvs_close(h);
  }
  return v;
}
static void nvsSet(const char *key, uint32_t v) {
  nvs_handle_t h;
  if (nvs_open("ble", NVS_READWRITE, &h) != ESP_OK) return;
  nvs_set_u32(h, key, v);
  nvs_commit(h);
  nvs_close(h);
}

bool wanted() { return nvsGet("on", 0) == 1; }
void setWanted(bool on) {
  if (on) nvsSet("trying", 0);  // switched on again by hand: another chance after a crash
  nvsSet("on", on);
}

// "trying" is 1 from the start of Bluetooth until it has run for 20 s. Still 1 at power-on = the module
// crashed on it last time, so leave it off. Without this it could crash at every start.
bool enabled() {
  static const bool on = wanted() && nvsGet("trying", 0) == 0;
  return on;
}

std::string code() {
  if (pin.empty()) {
    uint32_t v = nvsGet("pin", 0);
    if (v < 100000 || v > 999999) {
      v = 100000 + esp_random() % 900000;  // every module its own code, made once
      nvsSet("pin", v);
    }
    pin = std::to_string(v);
  }
  return pin;
}

State state() { return st; }
const char *stateName() {
  switch (st) {
    case State::Off: return "off";
    case State::NoMemory: return "not enough memory";
    case State::Crashed: return "crashed last time";
    case State::Waiting: return "waiting for the app";
    default: return "app connected";
  }
}

// ---------------------------------------------------------------- what NimBLE tells us (in its own task)
class ServerEvents : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *server, ble_gap_conn_desc *d) override {
    std::lock_guard<std::mutex> lk(mtx);
    questions.clear();
    reader.reset(), secretReader.reset();
    door.close();
    conn = d->conn_handle;
    session = session + 1;
    connected = true;
    st = State::Connected;
    server->updateConnParams(d->conn_handle, 12, 24, 0, 300);  // talk every 15..30 ms
  }
  void onDisconnect(NimBLEServer *) override {  // it starts advertising again by itself
    std::lock_guard<std::mutex> lk(mtx);
    connected = false;
    door.close();
    questions.clear();
    mtu = 23;
    st = State::Waiting;
  }
  void onMTUChange(uint16_t m, ble_gap_conn_desc *) override { mtu = m; }
};

class RxEvents : public NimBLECharacteristicCallbacks {
 public:
  explicit RxEvents(bool secret) : secret_(secret) {}

 private:
  const bool secret_;
  void onWrite(NimBLECharacteristic *c) override {
    const std::string v = c->getValue();
    {
      std::lock_guard<std::mutex> lk(mtx);
      for (auto &line : (secret_ ? secretReader : reader).feed(v.data(), v.size()))
        if (questions.size() < 16) questions.push_back({std::move(line), secret_});
    }
    xTaskNotifyGive(worker);
  }
};

// ---------------------------------------------------------------- answering (in our own task)
// NimBLE has a few packet buffers. When they are full a piece is refused: then wait and try it again.
static bool sendAll(const char *data, size_t n, uint32_t mine) {
  uint32_t since = millis();
  while (n) {
    if (!connected || session != mine || millis() - since > 5000) return false;
    const size_t piece = std::min<size_t>(n, mtu > 23 ? mtu - 3 : 20);
    os_mbuf *om = ble_hs_mbuf_from_flat(data, piece);
    if (!om || ble_gatts_notify_custom(conn, tx->getHandle(), om) != 0) {  // it frees om itself
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }
    data += piece;
    n -= piece;
    since = millis();
  }
  return true;
}

// Asks our own web server, like a browser on the module itself would. All addresses then work over
// Bluetooth without a second version of them.
static void askWeb(const bleproto::Request &r, Bytes &all) {
  all.clear();
  WiFiClient web;
  if (!web.connect(IPAddress(127, 0, 0, 1), 80, 2000)) return;
  const std::string q = bleproto::httpRequest(r);
  web.write((const uint8_t *)q.data(), q.size());
  const uint32_t t0 = millis();
  uint8_t buf[512];
  while (millis() - t0 < 8000 && all.size() < MAX_ANSWER) {
    const int n = web.available() ? web.read(buf, sizeof buf) : 0;
    if (n > 0) all.insert(all.end(), buf, buf + n);
    else if (!web.connected()) break;
    else vTaskDelay(pdMS_TO_TICKS(5));
  }
  web.stop();
}

static void answer(const Question &q, uint32_t mine) {
  bleproto::Request r;
  if (!bleproto::parse(q.line, r)) return;
  static Bytes &all = inPsram<Bytes>();
  int status;
  size_t body = 0;
  all.clear();
  if (r.verb == "PIN") {
    std::lock_guard<std::mutex> lk(mtx);
    status = door.tryCode(r.target, pin, millis());
  } else {
    bool open;
    {
      std::lock_guard<std::mutex> lk(mtx);
      open = door.open() && session == mine;
    }
    if (!open) status = 401;
    else if (!(q.secret ? bleproto::allowedSecret(r) : bleproto::allowed(r))) status = 403;
    else {
      askWeb(r, all);
      status = bleproto::httpStatus(all.data(), all.size(), body);
    }
  }
  const std::string head = bleproto::answerHead(r.id, status, all.size() - body);
  if (sendAll(head.data(), head.size(), mine)) sendAll(all.data() + body, all.size() - body, mine);
}

static void task(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    for (;;) {
      Question q;
      uint32_t mine;
      {
        std::lock_guard<std::mutex> lk(mtx);
        if (questions.empty()) break;
        q = std::move(questions.front());
        questions.pop_front();
        mine = session;
      }
      answer(q, mine);
    }
  }
}

// ---------------------------------------------------------------- start
void begin() {
  if (!enabled()) {
    if (wanted()) st = State::Crashed;
    return;
  }
  const size_t ram = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (ram < NEEDS_RAM) {
    st = State::NoMemory;
    Serial.printf("Bluetooth: only %u bytes free, not started\n", (unsigned)ram);
    return;
  }
  code();
  nvsSet("trying", 1);
  // Core 0 and the lowest priority: the sound and the voltages on core 1 don't notice it
  if (xTaskCreatePinnedToCore(task, "ble", 5120, nullptr, 1, &worker, 0) != pdPASS) {
    st = State::NoMemory;
    nvsSet("trying", 0);
    return;
  }
  NimBLEDevice::init("SynthPatch");
  NimBLEDevice::setMTU(247);
  NimBLEServer *server = NimBLEDevice::createServer();
  server->setCallbacks(new ServerEvents);
  NimBLEService *svc = server->createService(SERVICE_UUID);
  tx = svc->createCharacteristic(TX_UUID, NIMBLE_PROPERTY::NOTIFY);
  svc->createCharacteristic(RX_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR)->setCallbacks(new RxEvents(false));
  // The WiFi password goes over a characteristic of its own. The phone may only write there after pairing: it
  // then asks for the six digits by itself, and from then on everything between the two is encrypted. Nothing
  // else needs that, so the app works without pairing as long as you don't add a network.
  NimBLEDevice::setSecurityAuth(true, true, true);  // remember the phone, with a code, the modern kind
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);  // we show the code, the phone asks for it
  NimBLEDevice::setSecurityPasskey(std::stoul(pin));
  svc->createCharacteristic(SECRET_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC | NIMBLE_PROPERTY::WRITE_AUTHEN)
      ->setCallbacks(new RxEvents(true));
  svc->start();
  st = State::Waiting;
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(SERVICE_UUID);
  adv->setScanResponse(true);  // the name goes in there
  adv->start();
  Serial.printf("Bluetooth on, took %d KB\n", (int)(ram - heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)) / 1024);
}

void loop() {
  static bool proven = false;
  static const uint32_t since = millis();  // the first time loop() runs: right after begin()
  if (proven || !worker || millis() - since < PROVEN_MS) return;
  proven = true;
  nvsSet("trying", 0);
}

}  // namespace blelink

// Arduino asks this at power-on: false = it gives the memory of Bluetooth back
extern "C" bool btInUse() { return blelink::enabled(); }
