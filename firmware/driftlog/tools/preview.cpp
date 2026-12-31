// Renders the TFT pages on a PC, to PPM image files (convert to PNG with any image tool).
// Uses the very same ui.cpp / canvas.cpp as the firmware, with a dummy UiHost.
//
//   g++ -std=c++17 -Iinclude tools/preview.cpp src/ui.cpp src/canvas.cpp -o preview && ./preview out/
//
// C++ lesson: here the abstract class UiHost gets a second implementation (the first is in
// ui_task.cpp). The Ui can't tell the difference - that is what an interface is for.
#include <cmath>
#include <cstdio>
#include <string>

#include "splash.h"
#include "ui.h"

class FakeHost : public UiHost {
 public:
  void settingsChanged(const patch::Settings &) override {}
  bool btOn = false, btWant = false;
  bool btWanted() override { return btWant; }
  void setBtWanted(bool on) override { btWant = on; }
  bool btEnabled() override { return btOn; }
  std::string btCode() override { return "482913"; }
  std::string btState() override { return btOn ? "waiting for the app" : "off"; }
  void driftSetMode(int, int) override {}
  void trimVolts(int, float v) override { trimV = v; }
  float trimV = 0;
  OscMon mon[2];
  void monitorSet(int i, bool on, float limit) override { mon[i].setLimit(limit), mon[i].setOn(on); }
  void monitorRestart(int i) override { mon[i].restart(); }
  OscMon monitor(int i) override { return mon[i]; }
  octdrift::Status octS;
  octdrift::Status octStatus() override { return octS; }
  std::string octStart(const octdrift::Plan &c) override {
    octS.cfg = c, octS.state = octdrift::State::Running;
    return "";
  }
  abtest::Live ab;
  int calc = 0;
  bool play = false;
  abtest::Live abLive() override { return ab; }
  int thermalCalc() override { return calc; }
  void setThermalCalc(int v) override { calc = v; }
  bool thermalPlay() override { return play; }
  void setThermalPlay(bool on) override { play = on; }
  quickcal::Live ql;
  thermal::Adjust adj;
  quickcal::Live quickLive() override { return ql; }
  std::string quickStart() override { return ql.phase = quickcal::Phase::Measuring, ""; }
  warmup::Live wl;
  warmup::Live warmLive() override { return wl; }
  std::string warmStart(const warmup::Config &c) override { return wl.cfg = c, wl.running = true, ""; }
  std::string warmArm(bool on, const warmup::Config &c) override { return wl.cfg = c, wl.armed = on, ""; }
  adaptive::Live al;
  adaptive::Live adaptLive() override { return al; }
  std::string adaptStart(const adaptive::Config &c) override { return al.cfg = c, al.running = true, ""; }
  std::string adaptArm(bool on, const adaptive::Config &c) override { return al.cfg = c, al.armed = on, ""; }
  std::string quickApply() override { return ql.phase = quickcal::Phase::Verifying, ""; }
  thermal::Adjust thermalAdjust() override { return adj; }
  void setThermalAdjust(const thermal::Adjust &a, const char *) override { adj = a; }
  thermal::Slope thermalSlope(int o) override {
    static thermal::Cal c;
    thermal::builtin(c);
    return thermal::slopeOf(c, adj, o);
  }
  bool canUndoAdjust() override { return true; }
  void undoAdjust() override {}
  void voctSetOffset(int, float) override {}
  std::string octTune() override {
    octS.state = octdrift::State::Tuning;
    return "";
  }
  void octStop() override { octS.state = octdrift::State::Off; }
  void calMute(bool) override {}
  void driftSetQuant(int, float, float) override {}
  void driftLock(int) override {}
  void driftSnap(int) override {}
  void driftSetGain(int, float) override {}
  void driftResetCorr(int) override {}
  bool voctRecenter(int) override { return true; }
  void voctResetOffset(int) override {}
  void setBipolar(bool) override {}
  void setVoctSwap(bool) override {}
  void tunerOpen(int) override {}
  void tunerClose(int, float) override {}
  vref::State ref;
  vref::State refState() override { return ref; }
  std::string refSet(int m, int v) override {
    ref.mask = (uint8_t)m, ref.volts = (int8_t)v;
    return "";
  }
  void refLeave() override { ref.mask = 0; }
  void tunerLeds(int) override {}
  void toggleMute(int) override {}
  bool muted(int) override { return false; }
  void drumRecord() override {}
  void noteRecord(int) override {}
  voctcode::Code voctCode(int, float v) override { return voctcode::toCode(6553.6f, 0, true, v); }
  int zeroN[2] = {60, 60}, linSt = 0;
  VcoTable table;
  int voctZeroNote(int o) override { return zeroN[o]; }
  void setVoctZeroNote(int o, int n) override { zeroN[o] = n; }
  int voctLinState(int) override { return linSt; }
  void setVoctLin(int, bool on) override { linSt = on ? 3 : 2; }
  float voctLin(int, float v) override { return table.volts(v); }
  bool saveVoctTable(int, const VcoTable &t) override {
    table = t;
    linSt = 3;
    return true;
  }
  bool voctSwapped() override { return true; }
  float voctMargin() override { return 0.05f; }
  void setVoctMargin(float) override {}
  bool saveSweep(int, const std::string &, bool) override { return true; }
  bool running = true;
  bool seqRunning() override { return running; }
  void seqRun(bool on) override { running = on; }
  void screenOff() override {}
  // a made-up 29x29 "QR code" (finder squares + noise): only the layout matters here
  bool qr(const std::string &t, std::vector<uint8_t> &m, int &n) override {
    n = 29;
    m.assign(n * n, 0);
    uint32_t h = 2166136261u;
    for (char ch : t) h = (h ^ (uint8_t)ch) * 16777619u;
    for (int y = 0; y < n; y++)
      for (int x = 0; x < n; x++) {
        h = h * 1103515245u + 12345u;
        m[y * n + x] = (h >> 16) & 1;
      }
    for (int cx : {0, n - 7})
      for (int cy : {0, n - 7}) {
        if (cx && cy) continue;
        for (int y = 0; y < 7; y++)
          for (int x = 0; x < 7; x++)
            m[(cy + y) * n + cx + x] = (x == 0 || y == 0 || x == 6 || y == 6 || (x > 1 && x < 5 && y > 1 && y < 5));
      }
    return true;
  }
  std::vector<std::string> wifiSaved() override { return {"telenet-home", "studio"}; }
  std::vector<PatchEntry> patchList() override {
    return {{"My bass", "Saved", "Two oscillators", false, -1}, {"Live set", "Saved", "", false, -1, 1},
            {"Round Bass", "Bass", "Two oscillators", true, 0, 0}, {"Clock Hub", "Utilities", "", true, 1},
            {"Clock Divider", "Utilities", "", true, 2}};
  }
  void patchToggleInList(const PatchEntry &) override {}
  bool bipolar() override { return true; }
  int voctOctave(int o) override { return oct[o]; }
  void setVoctOctave(int o, int v) override { oct[o] = v; }
  int oct[2] = {0, 0};
  void patchLoad(const PatchEntry &) override {}
  void patchSave(const std::string &) override {}
  SaveState patchSaveState() override { return SaveState::Done; }
  std::string patchActive() override { return "Round Bass *"; }
  void wifiForget(const std::string &) override {}
  void wifiAdd(const std::string &, const std::string &) override {}
  void wifiScan() override {}
  bool wifiScanResults(std::vector<std::pair<std::string, int>> &o) override {
    o = {{"telenet-home", -48}, {"Proximus-5G", -63}, {"studio", -71}};
    return true;
  }
};

static void save(const Canvas &c, const std::string &path) {
  FILE *f = fopen(path.c_str(), "wb");
  fprintf(f, "P6\n%d %d\n255\n", Canvas::W, Canvas::H);
  for (int i = 0; i < Canvas::W * Canvas::H; i++) {
    uint16_t p = c.pixels()[i];
    unsigned char rgb[3] = {(unsigned char)((p >> 11) << 3), (unsigned char)(((p >> 5) & 63) << 2),
                            (unsigned char)((p & 31) << 3)};
    fwrite(rgb, 1, 3, f);
  }
  fclose(f);
}

int main(int argc, char **argv) {
  std::string dir = argc > 1 ? argv[1] : "./";
  patch::Settings s;
  // A patch like Jokke might set up
  s.out[0].mode = patch::OutMode::Lfo;
  s.out[1].mode = patch::OutMode::Envelope;
  s.out[2].mode = patch::OutMode::LfoGated;
  s.out[2].shape = 1;
  s.out[2].rate = 4.0f;
  s.out[3].mode = patch::OutMode::Envelope;
  s.out[3].trigger = patch::TRIG_SEQ;
  s.out[4].mode = patch::OutMode::Clock;
  s.out[4].div = patch::DIV_EIGHTH;
  s.out[5].mode = patch::OutMode::Gate;
  s.out[5].trigger = patch::TRIG_MIDI2;
  s.out[6].mode = patch::OutMode::Velocity;
  s.out[6].trigger = patch::TRIG_MIDI_ANY;
  s.voct[1] = patch::VoctFunc::Seq;

  FakeHost host;
  Ui ui(host, s);
  Canvas c;
  UiLive l;
  l.wifi = UiLive::Wifi::Connected;
  l.ip = "192.168.129.57";
  l.rssi = -58;
  l.clock = "14:05";
  l.shtOk = true;
  l.tempC = 22.4f;
  l.rh = 41.2f;
  l.fw = "driftlog-3.0";
  l.trig = 0x32;
  l.gates = 0x02;
  l.mutes = 0x80;
  l.drift[0] = {true, true, false, false, false, false, 1, 261.71f, 261.63f, 0.42f, 0.0031f, 2.003f};
  l.drift[1].external = true;
  l.voiceGate[0] = true;
  l.voiceNote[0] = 60;
  l.voiceNote[1] = 64;
  l.voctV[1] = 2.0f;
  l.logRecords = 1234;
  l.flashUsedKB = 720;
  l.flashTotalKB = 3392;
  l.uptimeS = 200000;
  l.tickUs = 85;
  // Some moving values for the scope
  auto frame = [&](int k) {
    for (int i = 0; i < 8; i++) l.cv[i] = patch::outCentre(i) + 3.0f * std::sin(k * 0.1f + i);
    l.cv[7] = 0;
    for (int i = 0; i < 8; i++) {
      l.phase[i] = 0.3f;
      l.hz[i] = s.out[i].rate;
      l.stage[i] = 2;
    }
    l.cv[0] = patch::outCentre(0) + s.out[0].offset + s.out[0].depth * std::sin(6.2831853f * 0.3f);
    l.cv[1] = 4.0f;
  };
  // Home: one output at a time. Draw a few hundred frames so the scope is full.
  auto run = [&](int frames) {
    static int k = 0;
    for (int f = 0; f < frames; f++) {
      frame(k++);
      ui.draw(c, l);
    }
  };
  for (int i = 0; i < 6; i++) {
    splash::draw(c, 0.3f + i * 0.45f, i / 5.0f, i < 2 ? "Starting" : i < 5 ? "Looking for the WiFi" : "Ready");
    save(c, dir + "00_loading" + std::to_string(i) + ".ppm");
  }
  run(200);
  save(c, dir + "01_home_cv1.ppm");
  ui.turn(1);  // CV2 (envelope)
  run(10);
  save(c, dir + "02_home_cv2.ppm");
  ui.turn(1);  // CV3
  run(10);
  save(c, dir + "03_home_cv3.ppm");
  ui.press();  // CV3 (LFO): edit the picture, 1st push = rate, 2nd = depth
  ui.press();
  ui.turn(3);
  run(1);
  save(c, dir + "03b_lfo_edit_depth.ppm");
  ui.back();  // cancel
  ui.longPress();  // long push = open CV3's settings
  ui.draw(c, l);
  save(c, dir + "04_output_lfo.ppm");
  ui.press();  // edit Mode
  ui.draw(c, l);
  save(c, dir + "05_output_edit.ppm");
  ui.back();   // stop editing
  ui.back();   // home
  ui.turn(-1);  // CV2 (envelope): push = attack, push = decay, push = sustain, push = release
  ui.press();
  ui.turn(6);
  run(1);
  save(c, dir + "06a_env_edit_attack.ppm");
  ui.press();
  ui.press();
  ui.turn(-5);
  run(1);
  save(c, dir + "06b_env_edit_sustain.ppm");
  ui.back();  // cancel
  run(1);
  save(c, dir + "06c_env_cancelled.ppm");
  ui.longPress();
  ui.draw(c, l);
  save(c, dir + "06_output_env.ppm");
  ui.home();
  ui.showOutput(0);
  ui.turn(9);  // V/oct B (MIDI)
  ui.draw(c, l);
  save(c, dir + "08_home_voct_b.ppm");
  ui.turn(-1);  // V/oct A (drift hold)
  ui.draw(c, l);
  save(c, dir + "07_home_voct_a.ppm");
  // Opens a line of the menu, or a line in one of its folders (v3.36), counted from 0
  enum { PATCHES = 1, SAVE, SEQUENCERS, NOTES, CONTROLS, TUNING, SYSTEM };
  auto open = [&](int line, int inFolder = -1) {
    ui.home();
    ui.menu();
    ui.turn(-20);
    ui.turn(line);
    ui.press();
    if (inFolder < 0) return;
    ui.turn(-20);
    ui.turn(inFolder);
    ui.press();
  };
  ui.menu();  // top button
  ui.draw(c, l);
  save(c, dir + "09_menu.ppm");
  for (int k = SEQUENCERS; k <= SYSTEM; k++) {
    open(k);
    ui.draw(c, l);
    save(c, dir + "09_menu_" + std::to_string(k) + ".ppm");
  }
  open(TUNING, 5);
  ui.draw(c, l);
  save(c, dir + "09_menu_voct.ppm");
  open(PATCHES);
  ui.turn(1);
  ui.draw(c, l);
  save(c, dir + "09b_patches.ppm");
  open(CONTROLS, 0);  // Buttons
  ui.draw(c, l);
  save(c, dir + "09c_buttons.ppm");
  open(NOTES, 0);  // MIDI
  ui.draw(c, l);
  save(c, dir + "10_midi.ppm");
  l.voices = 4;  // v3.35
  l.voiceNote[1] = 66, l.voiceNote[2] = 73, l.voiceNote[3] = 106, l.voiceGate[2] = true;
  ui.draw(c, l);
  save(c, dir + "10b_midi4.ppm");
  l.voices = 2;
  open(NOTES, 1);  // clock
  l.beat = true;
  ui.draw(c, l);
  save(c, dir + "11_clock.ppm");
  open(SEQUENCERS, 0);  // sequencer 1
  l.seqStep = 2;
  ui.draw(c, l);
  save(c, dir + "12_sequencer.ppm");
  open(TUNING, 0);  // tuner
  for (int k = 2; k < 6; k++) {
    l.in[0] = {true, 130.82f, 2.0f, (uint32_t)k};
    ui.draw(c, l);
  }
  save(c, dir + "13_tuner_in.ppm");
  ui.press();  // v3.68 V/oct A at a reference voltage
  ui.turn(1);
  ui.press();
  l.in[0] = {true, 262.9f, 2.0f, 7};
  l.in[1] = {true, 523.4f, 2.0f, 7};
  ui.draw(c, l);
  save(c, dir + "13b_tuner_a.ppm");
  ui.press();
  ui.turn(5);  // both, and one octave up
  ui.press();
  ui.turn(1);
  ui.press();
  ui.turn(1);
  for (int k = 8; k < 12; k++) {
    l.in[0].seq = l.in[1].seq = k;
    ui.draw(c, l);
  }
  save(c, dir + "13c_tuner_both.ppm");
  open(TUNING, 1);  // VCO calibration: step 1, tuning
  l.in[0] = {true, 64.9f, 2.0f, 3};
  ui.draw(c, l);
  save(c, dir + "14a_vco_cal_tune.ppm");
  ui.turn(2);
  ui.press();  // "Start measuring"
  ui.turn(-2);
  // A made-up VCO: main scale 1 cent narrow, the top octaves going wide (HF)
  for (int k = 10; k < 400; k++) {
    float v = host.trimV;
    double cents = v * (1200 - 1.0) + 16.0 * (v / 5) * (v / 5) * (v / 5) + 0.2 * std::sin(k * 1.7);
    l.in[0] = {true, (float)(65.6 * std::pow(2.0, cents / 1200)), 2.0f, (uint32_t)k};
    ui.draw(c, l);
  }
  save(c, dir + "14_vco_cal.ppm");
  open(TUNING, 4);  // pitch hold / quantize
  l.drift[0].mode = 2;
  ui.draw(c, l);
  ui.draw(c, l);
  save(c, dir + "14b_pitch.ppm");
  ui.home();
  ui.turn(-10);
  ui.turn(4);  // CV5 = clock
  run(60);
  save(c, dir + "15_home_cv5_clock.ppm");
  ui.press();
  ui.draw(c, l);
  save(c, dir + "16_output_clock.ppm");
  // WiFi: QR code page, add network, typing the password
  l.wifi = UiLive::Wifi::Connected;
  l.ip = "192.168.129.57";
  l.ssid = "telenet-home";
  open(SYSTEM, 3);  // QR code
  ui.draw(c, l);
  save(c, dir + "17_qr.ppm");
  // Key / scale page (3.13), A minor pentatonic
  ui.settings().scale.key = 9;
  ui.settings().scale.type = 8;
  open(NOTES, 2);  // Key / scale
  ui.draw(c, l);
  save(c, dir + "21_scale.ppm");
  open(SYSTEM, 2);  // Bluetooth: off, then on
  ui.press(), ui.turn(1), ui.press();
  if (!host.btWant) printf("Bluetooth did NOT switch on\n");
  ui.draw(c, l);
  save(c, dir + "60_bt_off.ppm");
  host.btOn = true;
  open(SYSTEM, 2);
  ui.draw(c, l);
  save(c, dir + "61_bt_on.ppm");
  open(SYSTEM, 1);  // WiFi
  l.hotspot = true;
  ui.draw(c, l);
  save(c, dir + "18_wifi.ppm");
  ui.turn(2);  // Add network
  ui.press();
  ui.draw(c, l);
  save(c, dir + "19_scan.ppm");
  ui.turn(1);
  ui.press();  // Proximus-5G: password
  for (int k : {15, 4, -2}) {
    ui.turn(k);
    ui.press();
  }
  ui.draw(c, l);
  save(c, dir + "20_password.ppm");
  // v3.65: the drum sequencer and the live view of the gates and buttons
  for (int k = 0; k < 8; k++) patch::setDrumJack(s, k, k < 6 ? k + 2 : -1);
  for (int k = 0; k < 64; k++)
    for (int d = 0; d < 8; d++)
      if (k % (d + 2) == 0) s.drum.hit[d][k >> 3] |= 1 << (k & 7);
  s.drum.on = 1, l.drumStep = 4, l.drumOut = 9;
  open(SEQUENCERS, 3);
  ui.turn(6), ui.longPress(), ui.press();
  ui.draw(c, l);
  save(c, dir + "23_drums_edit.ppm");
  open(SEQUENCERS, 4);
  ui.draw(c, l);
  save(c, dir + "24_drums_settings.ppm");
  ui.showOutput(0);  // also closes an open edit
  ui.turn(-20);  // Live is the first page: the encoder stops there
  s.button[0].func = patch::BtnFunc::DrumPad, s.button[7].func = patch::BtnFunc::Record, s.button[2].func = patch::BtnFunc::Gate;
  s.out[4].mode = patch::OutMode::Envelope, s.out[4].trigger = patch::TRIG_BTN1 + 2;
  l.gates = 0x21, l.buttons = 0;
  ui.draw(c, l);
  l.buttons = 4;
  ui.draw(c, l);
  save(c, dir + "25_live.ppm");
  ui.press(), ui.draw(c, l);  // the whole panel
  save(c, dir + "27_panel_all.ppm");
  ui.back(), ui.turn(3), ui.back(), ui.draw(c, l);  // Back on CV 3: only gate 3 and button 3
  save(c, dir + "27_panel_cv3.ppm");
  ui.turn(1), ui.press(), ui.turn(5), ui.press(), ui.turn(-5), ui.draw(c, l);
  save(c, dir + "27_panel_cv3_edit.ppm");
  ui.home(), ui.turn(6), ui.back(), ui.draw(c, l);
  save(c, dir + "27_panel_voct.ppm");
  l.drumStep = -1, s.drum.on = 0;
  ui.home(), ui.showOutput(4);
  ui.draw(c, l);
  save(c, dir + "26_select_cv5.ppm");
  ui.menu();
  ui.turn(-20);
  ui.draw(c, l);
  save(c, dir + "27_menu.ppm");
  open(CONTROLS, 1);
  ui.draw(c, l);
  save(c, dir + "28_gates.ppm");
  // v3.29: the patch bank, its categories, and Utilities with the calibration
  ui.home();
  ui.showOutput(0);
  ui.turn(10);
  ui.draw(c, l);
  save(c, dir + "29_bank_home.ppm");
  ui.press();
  ui.draw(c, l);
  save(c, dir + "30_bank.ppm");
  ui.press();  // sort by patching style instead
  ui.draw(c, l);
  save(c, dir + "31_bank_style.ppm");
  ui.turn(1);
  ui.press();
  ui.draw(c, l);
  save(c, dir + "48_style_patches.ppm");
  ui.turn(-9);
  ui.press();
  ui.draw(c, l);
  save(c, dir + "49_style_cables.ppm");
  // v3.43: hold on the patch bank = save; back on a CV = its settings, back again = that CV
  ui.home();
  ui.showOutput(0);
  ui.turn(10);
  ui.longPress();
  ui.draw(c, l);
  save(c, dir + "50_save.ppm");
  ui.press();
  ui.draw(c, l);
  save(c, dir + "51_save_name.ppm");
  ui.longPress();
  ui.draw(c, l);
  save(c, dir + "52_saved.ppm");
  ui.showOutput(1, "Soft Piano");
  s.envCurve[1] = 1;
  ui.draw(c, l);
  save(c, dir + "53_opened.ppm");
  ui.back();
  ui.draw(c, l);
  save(c, dir + "54_cv_back.ppm");
  ui.back();
  ui.draw(c, l);
  save(c, dir + "55_cv_back2.ppm");
  ui.openTool(Ui::Tool::Calibration);
  ui.draw(c, l);
  save(c, dir + "32_calibration.ppm");
  // v3.30: the piano sweep, halfway and at the end, on an oscillator that is a little too wide
  ui.home();
  l.drift[0].external = false;
  l.bipolar = true;
  ui.openTool(Ui::Tool::Sweep);
  host.trimV = 0;
  l.in[0] = {true, 263.0f, 2.0f, 999};
  ui.draw(c, l);
  save(c, dir + "36_sweep_tune.ppm");
  ui.press();
  for (int k = 1; k < 1500; k++) {
    float v = std::isnan(host.trimV) ? 0 : host.trimV;
    l.in[0] = {true, (float)(261.6 * std::pow(2.0, v * 1.004 - (v > 3 ? (v - 3) * 0.012 : 0))), 2.0f, (uint32_t)(1000 + k)};
    ui.draw(c, l);
    if (k == 350) save(c, dir + "34_sweep.ppm");
  }
  save(c, dir + "35_sweep_done.ppm");
  // v3.33: use it as the correction, then sweep again with it
  ui.turn(2);
  ui.press();
  ui.draw(c, l);
  save(c, dir + "37_sweep_used.ppm");
  ui.turn(-2);
  ui.press();
  for (int k = 1500; k < 3000; k++) {
    float v = std::isnan(host.trimV) ? 0 : host.trimV;
    l.in[0] = {true, (float)(261.6 * std::pow(2.0, v * 1.004 - (v > 3 ? (v - 3) * 0.012 : 0))), 2.0f, (uint32_t)(1000 + k)};
    ui.draw(c, l);
  }
  save(c, dir + "38_sweep_check.ppm");
  // v3.47.2: calibration with C4 at 0 V, on an oscillator that is too low, and with one bad note
  ui.home(), ui.openTool(Ui::Tool::Calibration);
  l.in[0] = {false, 0, 1.2f, 5000};
  ui.draw(c, l);
  save(c, dir + "56_cal_low.ppm");
  for (int k = 5001; k < 5400; k++) {
    float v = std::isnan(host.trimV) ? 0 : host.trimV;
    l.in[0] = {v > -1.5f, (float)(261.6 * std::pow(2.0, v)), 2.0f, (uint32_t)k};
    ui.draw(c, l);
  }
  save(c, dir + "57_cal_badnote.ppm");
  l.in[0] = {true, 263.0f, 2.0f, 6000};
  // v3.47: the multi-octave drift test: before, tuning, and running with its three tables
  ui.openTool(Ui::Tool::OctDrift);
  ui.draw(c, l);
  save(c, dir + "50_oct_off.ppm");
  ui.press();
  host.octS.nowCt[0] = 1.4f, host.octS.nowCt[1] = -1450;
  ui.draw(c, l);
  save(c, dir + "51_oct_tune.ppm");
  {
    octdrift::Status &s = host.octS;
    s.state = octdrift::State::Running;
    s.elapsedS = 8 * 3600 + 35 * 60, s.nextS = 222, s.done = 104, s.failed = 1, s.climateOk = true, s.tempC = 22.45f, s.have = true;
    for (int o = 0; o < 2; o++) {
      for (int i = 0; i < octdrift::STEPS; i++) {
        s.drift[o][i] = 8.2f - o * 0.3f + 0.2f * octdrift::voltsOf(i);
        s.last.step[i].osc[o].hz = octdrift::targetHz(i) * std::pow(2.0, (9 - o + (o ? -0.1 : 0.26) * octdrift::voltsOf(i)) / 1200);
      }
      s.spanDrift[o] = o ? -0.5f : 1.3f;
    }
    s.last.step[6].osc[1].hz = NAN, s.last.step[6].osc[1].flags = octdrift::flag::NO_SIGNAL, s.drift[1][6] = NAN;
  }
  ui.home(), ui.menu();
  for (int k = 0; k < 12 && ui.current()->title() != "Tuning"; k++) {  // find the folder
    ui.press();
    if (ui.current()->title() == "Tuning") break;
    ui.home(), ui.menu(), ui.turn(-40);
    for (int n = 0; n <= k; n++) ui.turn(1);
  }
  ui.draw(c, l);
  save(c, dir + "55_tuning_busy.ppm");
  ui.home(), ui.openTool(Ui::Tool::OctDrift);
  ui.draw(c, l);
  save(c, dir + "52_oct_run.ppm");
  ui.press(), ui.turn(1), ui.press(), ui.draw(c, l);
  save(c, dir + "53_oct_notes.ppm");
  ui.press(), ui.turn(1), ui.press(), ui.draw(c, l);
  save(c, dir + "54_oct_octaves.ppm");
  ui.home();
  {  // v3.48: all 88 keys
    const octdrift::Status six = host.octS;
    octdrift::Status &s = host.octS;
    s.cfg = octdrift::Plan::standard(true), s.step = 40, s.steps = 97, s.key = 61, s.down = true, s.tookS = 193, s.missed = 1, s.fileKb = 1520, s.sd = true;
    s.good[0] = 9120, s.bad[0] = 32, s.good[1] = 9152;
    s.rms[0] = 0.82f, s.rms[1] = 0.41f, s.perOct[0] = -0.3f, s.perOct[1] = 0.12f, s.refDrift[0] = 4.2f, s.refDrift[1] = 3.9f;
    ui.openTool(Ui::Tool::KeyDrift);
    ui.draw(c, l);
    save(c, dir + "58_keys_run.ppm");
    s = octdrift::Status();
    // v3.59 the thermal validation, in a cold room
    s.state = octdrift::State::Running, s.cfg = octdrift::Plan::standard(true, true), s.step = 60, s.steps = 97, s.key = 78, s.down = true;
    s.elapsedS = 25500, s.done = 42, s.tookS = 352, s.fileKb = 510, s.sd = true, s.climateOk = true, s.tempC = 18.4f;
    s.good[0] = s.good[1] = 3696;
    abtest::Live &t = host.ab;
    t.haveSweep = true, t.filteredC = 18.42f, t.refTemp = 23.5f, t.rate = -0.05f, t.beyond = true, t.comp = true;
    t.rawRms[0] = 31.24f, t.rawRms[1] = 29.87f, t.compRms[0] = 0.82f, t.compRms[1] = 0.61f, t.p95[0] = 1.48f, t.p95[1] = 1.12f;
    t.max[0] = 2.71f, t.max[1] = 2.08f, t.better[0] = 97.4f, t.better[1] = 98.0f;
    ui.openTool(Ui::Tool::Thermal);
    ui.draw(c, l);
    save(c, dir + "58b_thermal_run.ppm");
    s.state = octdrift::State::Off, s.note = "Stopped";
    ui.draw(c, l);
    save(c, dir + "58c_thermal_off.ppm");
    s = octdrift::Status();
    ui.home(), ui.openTool(Ui::Tool::KeyDrift);
    ui.draw(c, l);
    ui.turn(1), ui.turn(1), ui.draw(c, l);
    save(c, dir + "59_keys_off.ppm");
    ui.home();
    s = six;
  }
  ui.openTool(Ui::Tool::OctDrift);
  ui.turn(1), ui.press(), ui.turn(1), ui.press();
  if (host.octS.state != octdrift::State::Off) printf("the drift test did NOT stop\n");
  host.octS = octdrift::Status();
  ui.home();
  // v3.61 Quick Cal: nothing yet, measuring, the suggestion, and what it did
  ui.openTool(Ui::Tool::Quick);
  ui.draw(c, l), save(c, dir + "61a_quick.ppm");
  host.ql.phase = quickcal::Phase::Measuring, host.ql.done = 9, host.ql.key = 84;
  ui.draw(c, l), save(c, dir + "61b_quick_run.ppm");
  host.ql.phase = quickcal::Phase::Suggest;
  for (int o = 0; o < 2; o++) {
    quickcal::Result &r = host.ql.now[o];
    r.verdict = o ? quickcal::Verdict::Curved : quickcal::Verdict::Adjust;
    r.slope = o ? 6.03 : 5.03, r.suggested = -r.slope, r.rms = o ? 12.99 : 10.83, r.predicted = o ? 1.05 : 0.92;
  }
  ui.draw(c, l), ui.turn(1), ui.draw(c, l), save(c, dir + "61c_quick_suggest.ppm");
  host.ql.phase = quickcal::Phase::Verified;
  for (int o = 0; o < 2; o++) host.ql.before[o] = host.ql.now[o].rms, host.ql.predicted[o] = host.ql.now[o].predicted, host.ql.now[o].rms = 0.97, host.ql.now[o].slope = 0.04, host.ql.now[o].verdict = quickcal::Verdict::Good, host.adj.trim[o] = -5.03f - o;
  ui.draw(c, l), save(c, dir + "61d_quick_done.ppm");
  host.ql = quickcal::Live(), host.adj = thermal::Adjust();
  ui.home();
  // v3.41: the oscillator monitor: off, one oscillator after nine hours and one that waits, and a warning
  ui.openTool(Ui::Tool::Monitor);
  ui.draw(c, l);
  save(c, dir + "39_monitor_off.ppm");
  ui.press(), ui.turn(1), ui.press();
  ui.turn(1), ui.press();
  for (int k = 0; k < 12; k++) ui.turn(1);  // one by one: a fast turn takes bigger steps
  ui.press();
  if (!host.mon[1].on() || host.mon[1].limit() != 12) printf("the monitor is NOT on with a limit of 12 ct\n");
  for (int k = 0; k < 9 * 3600; k++) {
    const float d = 14 * (1 - std::exp(-k / 6000.0f)) + 1.5f * std::sin(k / 2500.0f);
    host.mon[0].add(261.626f * std::pow(2.0f, d / 1200), 0);
  }
  for (int k = 0; k < 8; k++) host.mon[1].add(k < 6 ? 131.2f : 160.0f, 0);
  ui.draw(c, l);
  save(c, dir + "40_monitor.ppm");
  ui.home();
  for (int i = 0; i < 2; i++) l.drift[i].monNote = host.mon[i].note(), l.drift[i].monDev = host.mon[i].deviation();
  ui.warn(1);
  ui.draw(c, l);
  save(c, dir + "47_monitor_warning.ppm");
  ui.press();  // only closes the warning
  ui.home();
  ui.menu();
  ui.turn(-20);
  ui.press();
  ui.draw(c, l);
  save(c, dir + "33_menu_stop.ppm");
  // v3.38: a quantizer on CV3, and a CC straight to jack CV4
  ui.settings().out[2].mode = patch::OutMode::Quantizer;
  ui.settings().extra[2].qscale = 3, ui.settings().extra[2].qkey = 2;
  ui.settings().extra[3].jackKind = (uint8_t)patch::JackKind::Value, ui.settings().extra[3].jackSrc = (uint8_t)patch::ModSrc::CcOut1;
  ui.home();
  ui.showOutput(0), ui.turn(2);
  ui.draw(c, l);
  save(c, dir + "41_quantizer.ppm");
  ui.press();
  ui.draw(c, l);
  save(c, dir + "42_quantizer_page.ppm");
  ui.home();
  ui.turn(1);
  ui.draw(c, l);
  save(c, dir + "43_direct_jack.ppm");
  // v3.40: a wobble on CV3, playing a pitch
  ui.settings().out[2].mode = patch::OutMode::Wobble;
  ui.settings().out[2].depth = patch::WOBBLE_DEPTH, ui.settings().out[2].rate = patch::WOBBLE_RATE;
  ui.home();
  ui.showOutput(0), ui.turn(2);
  ui.draw(c, l);
  save(c, dir + "45_wobble.ppm");
  ui.press();
  ui.draw(c, l);
  save(c, dir + "46_wobble_page.ppm");
  printf("ok\n");
  {  // v3.44 the Record page: standing still, counting, recording
    ui.home();
    ui.showOutput(0);
    ui.back();
    for (int i = 0; i < 64; i++) patch::stepNote(s, 0, 0, i) = i % 3 ? 0 : 60;
    s.seq.steps = 64;
    s.seqBank[0].bank = 0;
    s.seqMore[0].recBars = 4;
    l.seqBank[0] = 0;
    l.seqStep = 20;
    ui.draw(c, l);
    save(c, dir + "90_record.ppm");
    l.noteRec = 2;
    l.noteBeat = 3;
    l.noteBars = 4;
    s.bar.beats = 4;
    ui.draw(c, l);
    save(c, dir + "91_record_count.ppm");
    l.noteRec = 3;
    l.noteBar = 2;
    ui.draw(c, l);
    save(c, dir + "92_record_rec.ppm");
    ui.back();
    ui.draw(c, l);
    save(c, dir + "93_record_home.ppm");
  }
  {  // v3.64 the three-point test: idle, running, all keys at the end
    ui.openTool(Ui::Tool::Adaptive);
    ui.draw(c, l);
    save(c, dir + "97_adaptive.ppm");
    adaptive::Live &a = host.al;
    a.running = a.have = true;
    a.elapsedS = 754, a.leftS = 4986, a.sweeps = 14, a.step = 6, a.key = 72, a.way = adaptive::ADAPTIVE;
    a.scale[0] = 2.41f, a.scale[1] = -3.12f;
    const float r[2][3] = {{32.4f, 7.8f, 0.84f}, {41.2f, 9.2f, 1.13f}};
    memcpy(a.rms, r, sizeof r);
    ui.draw(c, l);
    save(c, dir + "98_adaptive_run.ppm");
    a.last = true, a.steps = 97, a.step = 40, a.leftS = 199;
    ui.draw(c, l);
    save(c, dir + "99_adaptive_88.ppm");
    a = adaptive::Live();
  }
  {  // v3.62 the warm-up test: idle, armed, running
    ui.openTool(Ui::Tool::Warmup);
    ui.draw(c, l);
    save(c, dir + "94_warmup.ppm");
    host.wl.armed = true;
    ui.draw(c, l);
    save(c, dir + "95_warmup_armed.ppm");
    warmup::Live &w = host.wl;
    w.running = w.have = true, w.elapsedS = 1260, w.step = 3, w.key = 48;
    w.first[0] = 38.2f, w.first[1] = -47.6f, w.c4[0] = 3.1f, w.c4[1] = -4.2f, w.scale[0] = 0.7f, w.scale[1] = -0.3f, w.rms[0] = 0.8f, w.rms[1] = 0.94f;
    ui.draw(c, l);
    save(c, dir + "96_warmup_run.ppm");
  }
}
