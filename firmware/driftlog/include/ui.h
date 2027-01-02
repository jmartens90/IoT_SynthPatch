// ui.h - the menu and pages on the TFT.
//
// C++ lessons in this file
// ------------------------
// * COMPOSITE PATTERN: a menu page holds a list of Items, and one kind of Item (Link) opens
//   another page. So menus nest as deep as you like, and drawing/navigating code doesn't care
//   how deep it is.
// * INTERFACE / DEPENDENCY INVERSION: the UI doesn't know about DACs, WiFi or NVS. Everything it
//   needs from the firmware goes through the abstract class UiHost. The firmware implements it
//   (ui_task.cpp); the PC preview tool implements it with dummies. That is why this file and
//   ui.cpp compile on a PC.
// * std::function + LAMBDAS: an Item gets small functions "how to read the value" and "how to
//   write it" instead of a raw pointer, so one Choice class works for settings, the drift loop's
//   Hold/Free and anything else.
// * std::unique_ptr in a std::vector: the Ui OWNS all pages and items; they are deleted with it.
#pragma once
#include <stdint.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "canvas.h"
#include "abtest.h"
#include "quickcal.h"
#include "adaptive.h"
#include "warmup.h"
#include "octdrift.h"
#include "oscmon.h"
#include "patch.h"
#include "toolview.h"
#include "vcotable.h"
#include "voctcode.h"
#include "vref.h"

// ---------------------------------------------------------------- live values for the screen
// Filled in ~20 times a second by the firmware (or with made-up values by the preview tool).
struct UiLive {
  float cv[patch::NUM_OUT] = {};
  float phase[patch::NUM_MODULES] = {};  // LFO phase 0..1
  uint8_t stage[patch::NUM_MODULES] = {};  // envelope: 0 idle 1 attack 2 decay 3 sustain 4 release
  float hz[patch::NUM_MODULES] = {};       // LFO rate now
  uint16_t trig = 0;     // bit n = module n is triggered
  uint8_t gates = 0, mutes = 0;        // bit n = output / gate n
  uint8_t buttons = 0, drumOut = 0;    // v3.65: bit n = button n is on / drum n is high
  bool voiceGate[4] = {};
  uint8_t voiceNote[4] = {60, 60, 60, 60}, voiceVel[4] = {};
  uint8_t voices = 2, modWheel = 0;
  float bend = 0;
  uint32_t midiMessages = 0;
  uint32_t midiBytes = 0, midiAgeMs = UINT32_MAX;  // MIDI input check
  uint8_t midiLastCh = 0;
  float voctV[2] = {};
  float bpm = 120;          // master clock
  bool clockExt = false, clockRunning = true, beat = false;
  int seqStep = 0;          // sequencer
  int seqStep2 = -1;        // sequencer 2, -1 = off
  int drumStep = -1;        // v3.25 drum sequencer, -1 = not playing
  // v3.44 note recording: 0 = no, 1 = waits for the bar, 2 = counts, 3 = records
  uint8_t noteRec = 0, noteBeat = 0, noteBar = 0, noteBars = 0, noteSeq = 0, noteTick = 0;
  int seqBank[2] = {0, 0};  // v3.28 the bank each sequencer plays, 0..7
  int drumPat = 0;          // v3.26 the pattern that plays, 0..7
  uint8_t rec = 0;          // drum recording: 1 = waits for the downbeat, 2 = records
  int recBeat = 0;          // beats until it starts / beats recorded
  uint8_t seqNote = 36;
  bool seqGate = false;

  struct Drift {  // one drift-hold loop (0 = J26 -> J23, 1 = J28 -> J22)
    bool hold = true, signal = false, external = false, paused = false, clamped = false, noResponse = false;
    uint8_t mode = 1;  // 0 = free, 1 = hold, 2 = quantize
    float hz = 0, targetHz = 0, errCents = 0, corrV = 0, outV = 0, gain = 0.05f, qSpeed = 0.5f, qAmount = 1.0f;
    float offsetV = 0;    // recenter offset
    int monNote = 60;     // oscillator monitor: the note and how far off it is, for the warning
    float monDev = 0;
    bool settled = true;  // pitch still for 5 s (hold corrects); false = being played, hold waits
  } drift[2];
  bool bipolar = false;  // SW3
  bool voctSwap = true;  // V/oct pairing: true = in L -> J22, in R -> J23

  struct Input {  // fast (0.25 s) frequency reading of audio input L / R
    bool valid = false;
    float hz = 0, vpp = 0;
    uint32_t seq = 0;
  } in[2];

  bool shtOk = false;
  float tempC = 0, rh = 0;
  enum class Wifi : uint8_t { Off, Connecting, Connected } wifi = Wifi::Off;
  bool wifiPowerSave = false;
  std::string ip;
  uint32_t audioFps = 0, audioLost = 0;  // v3.72.3 samples per second that arrive, blocks lost since the start
  int rssi = 0;
  bool hotspot = false;  // the setup hotspot (SynthPatch-Setup) is open
  std::string ssid;      // the network it is on
  std::string netDiag4;  // slowest web request + last request
  std::string netDiag3;  // engine time per part (us)
  std::string netDiag2;  // loops per second of the web/OTA loop, engine tick time
  std::string netDiag;   // drops / last reason / WiFi.begin calls
  std::string netInfo;   // v3.15.1 diagnostics: gateway, channel, last bytes of the router MAC, power save
  std::string clock;  // "14:05" local time, empty if not known yet
  uint32_t logRecords = 0, flashUsedKB = 0, flashTotalKB = 0, uptimeS = 0, tickUs = 0, load = 0;
  bool sd = false;
  std::string fw;
};

// ---------------------------------------------------------------- what the UI asks the firmware
class UiHost {
 public:
  virtual ~UiHost() = default;
  virtual void settingsChanged(const patch::Settings &s) = 0;  // engine + save to flash
  virtual void driftSetMode(int ch, int mode) = 0;  // 0 free, 1 hold, 2 quantize
  virtual void driftSetQuant(int ch, float speed, float amount) = 0;
  virtual void driftLock(int ch) = 0;        // target = current frequency
  virtual void driftSnap(int ch) = 0;        // target = nearest note to the current frequency
  virtual void driftSetGain(int ch, float g) = 0;  // how fast the loop corrects
  virtual void driftResetCorr(int ch) = 0;
  virtual bool voctRecenter(int ch) = 0;    // measure once, offset to the nearest note (false = no signal)
  virtual void voctResetOffset(int ch) = 0;
  virtual void setBipolar(bool bi) = 0;       // SW3 position
  virtual void setVoctSwap(bool s) = 0;       // which V/oct jack goes with which audio input
  virtual void tunerOpen(int input) = 0;      // pause the drift loop of that input
  virtual void tunerClose(int input, float tunedHz) = 0;  // tunedHz > 0: hold this note from now on
  // v3.68 the reference voltage of the tuner (vref.h). mask: 1 = V/oct A, 2 = B, 3 = both, 0 = let go; "" = done
  virtual vref::State refState() { return {}; }
  virtual std::string refSet(int /*mask*/, int /*volts*/) { return ""; }
  virtual void refLeave() {}                  // the tuner page closes
  virtual int refZero(int /*o*/) { return 60; }  // the note at 0 V
  virtual void tunerLeds(int mask) = 0;       // -1 = mute LEDs back to normal
  virtual void trimVolts(int input, float volts) = 0;  // VCO calibration: exact V/oct voltage (NAN = base)
  virtual voctcode::Code voctCode(int input, float volts) = 0;  // v3.32: its DAC code, and if it clips
  virtual void calMute(bool on) = 0;          // VCO calibration: all CV outputs held at 0 V
  virtual bool saveSweep(int input, const std::string &csv, bool check) = 0;  // v3.30: the logfile of oscillator 0 / 1
  // Oscillator monitor (oscmon.h). limit in cents: warn above it, 0 = never
  virtual void monitorSet(int input, bool on, float limit) = 0;
  virtual void monitorRestart(int input) = 0;
  virtual OscMon monitor(int input) = 0;
  // v3.47 the multi-octave drift test (octdrift.h). start and tune: "" = ok, else why not
  virtual octdrift::Status octStatus() = 0;
  virtual std::string octStart(const octdrift::Plan &c) = 0;
  // v3.59 the thermal validation (abtest.h). Calculation: 0 = plain formula, 1 = exact, 2 = in turns
  virtual abtest::Live abLive() = 0;
  virtual int thermalCalc() = 0;
  virtual void setThermalCalc(int v) = 0;
  virtual bool thermalPlay() = 0;  // is the table also used when you just play?
  virtual void setThermalPlay(bool on) = 0;
  // v3.61 Quick Cal and the trims (quickcal.h, thermalcal.h). octStop also stops Quick Cal
  virtual quickcal::Live quickLive() = 0;
  virtual std::string quickStart() = 0;
  virtual std::string quickApply() = 0;
  virtual thermal::Adjust thermalAdjust() = 0;
  virtual void setThermalAdjust(const thermal::Adjust &a, const char *why) = 0;
  virtual thermal::Slope thermalSlope(int osc) = 0;  // the numbers that count now: of the table, or adjusted
  virtual bool canUndoAdjust() = 0;
  virtual void undoAdjust() = 0;
  virtual void voctSetOffset(int ch, float cents) = 0;
  // v3.62 the warm-up test (warmup.h). octStop stops it too
  virtual warmup::Live warmLive() = 0;
  virtual std::string warmStart(const warmup::Config &c) = 0;
  virtual std::string warmArm(bool on, const warmup::Config &c) = 0;
  // v3.64 the three-point test (adaptive.h), the same way
  virtual adaptive::Live adaptLive() = 0;
  virtual std::string adaptStart(const adaptive::Config &c) = 0;
  virtual std::string adaptArm(bool on, const adaptive::Config &c) = 0;
  virtual std::string octTune() = 0;
  virtual void octStop() = 0;
  virtual void toggleMute(int out) = 0;
  virtual bool muted(int out) = 0;
  virtual bool seqRunning() = 0;                       // v3.29: the clock runs
  virtual void seqRun(bool on) = 0;
  virtual void drumRecord() = 0;                       // v3.25: the drum Record button
  virtual void noteRecord(int seq) = 0;                // v3.44: record / stop on sequencer 0 / 1
  virtual void screenOff() = 0;
  // QR code of `text`: size x size modules, mods[y * size + x] = 1 for a dark square
  virtual bool qr(const std::string &text, std::vector<uint8_t> &mods, int &size) = 0;
  // WiFi networks (wifinet.h)
  virtual std::vector<std::string> wifiSaved() = 0;
  virtual void wifiForget(const std::string &ssid) = 0;
  virtual void wifiAdd(const std::string &ssid, const std::string &pass) = 0;  // save + connect
  virtual void wifiScan() = 0;
  // v3.50 Bluetooth (blelink.h): the setting counts from the next start
  virtual bool btWanted() { return false; }
  virtual bool btEnabled() { return false; }
  virtual void setBtWanted(bool) {}
  virtual std::string btCode() { return ""; }
  virtual std::string btState() { return "off"; }
  virtual void restartModule() {}
  // v3.69 Prepare for shutdown: "" = asked, it takes a moment. shutdownS = seconds left to switch the power off, 0 = no
  virtual std::string prepareOff() { return ""; }
  virtual int shutdownS() { return 0; }
  virtual bool wifiScanResults(std::vector<std::pair<std::string, int>> &out) = 0;  // false = still scanning
  // v3.20 patches: saved ones first, then the presets; load = asked now, done a moment later
  struct PatchEntry {
    std::string name, cat, style;  // style: see STYLES in presets.h, "" = none
    bool preset;
    int index;
    int slot = -1;  // place in the patch list (v3.22), -1 = not in it
  };
  virtual std::vector<PatchEntry> patchList() = 0;
  virtual void patchToggleInList(const PatchEntry &e) = 0;  // into / out of the patch list
  virtual bool bipolar() = 0;  // the SW3 setting: true = -5..+5 V
  virtual int voctOctave(int o) = 0;  // octaves added to the notes on V/oct A (0) or B (1)
  virtual void setVoctOctave(int o, int oct) = 0;
  // v3.33, see tuner.h
  virtual int voctZeroNote(int o) = 0;
  virtual void setVoctZeroNote(int o, int note) = 0;  // only at -5..+5 V
  virtual int voctLinState(int o) = 0;                // 0 = no table, 1 = doesn't fit now, 2 = off, 3 = on
  virtual void setVoctLin(int o, bool on) = 0;
  virtual float voctLin(int o, float volts) = 0;      // what the table adds, also when it is off
  virtual bool saveVoctTable(int o, const VcoTable &t) = 0;
  virtual bool voctSwapped() = 0;
  virtual float voctMargin() = 0;
  virtual void setVoctMargin(float volts) = 0;
  virtual void patchLoad(const PatchEntry &e) = 0;
  // v3.43 save the live patch: asked now, done a moment later
  enum class SaveState : uint8_t { None, Busy, Done, Failed };
  virtual void patchSave(const std::string &name) = 0;
  virtual SaveState patchSaveState() = 0;
  virtual std::string patchActive() = 0;  // name of the patch playing now ("" = none)
};

class Ui;

// ---------------------------------------------------------------- menu items
class Item {
 public:
  explicit Item(std::string label) : label_(std::move(label)) {}
  virtual ~Item() = default;
  virtual std::string label() const { return label_; }
  virtual std::string value() const { return ""; }
  virtual bool editable() const { return false; }  // true: push, then turn to change the value
  virtual void change(int /*detents*/) {}
  virtual void press(Ui & /*ui*/) {}                // for non-editable items: do / open something
  virtual uint16_t valueColour() const { return col::DIM; }

  bool visible() const { return !visibleIf_ || visibleIf_(); }
  // Returns `this`, so it can be chained when building a menu: add(...)->showIf(...)
  Item *showIf(std::function<bool()> f) {
    visibleIf_ = std::move(f);
    return this;
  }
  std::function<int(const UiLive &)> dot;  // optional live LED next to the value: -1 none, 0 off, 1 on

 protected:
  std::string label_;
  std::function<bool()> visibleIf_;
};

// One of a list of names (mode, shape, trigger...).
class Choice : public Item {
 public:
  Choice(std::string label, std::vector<std::string> names, std::function<int()> get, std::function<void(int)> set)
      : Item(std::move(label)), names_(std::move(names)), get_(std::move(get)), set_(std::move(set)) {}
  std::string value() const override;
  bool editable() const override { return true; }
  void change(int d) override;
  uint16_t valueColour() const override { return col::TEXT; }

 private:
  std::vector<std::string> names_;
  std::function<int()> get_;
  std::function<void(int)> set_;
};

// A number with a range. Log = every click multiplies (good for times and rates, which span
// 1 ms .. 10 s); Linear = every click adds `step`.
class Number : public Item {
 public:
  enum class Scale { Linear, Log };
  Number(std::string label, std::function<float()> get, std::function<void(float)> set, float min, float max,
         float step, Scale scale, std::string unit, int decimals)
      : Item(std::move(label)), get_(std::move(get)), set_(std::move(set)), min_(min), max_(max), step_(step),
        scale_(scale), unit_(std::move(unit)), decimals_(decimals) {}
  std::string value() const override;
  bool editable() const override { return true; }
  void change(int d) override;
  uint16_t valueColour() const override { return col::TEXT; }

 private:
  std::function<float()> get_;
  std::function<void(float)> set_;
  float min_, max_, step_;
  Scale scale_;
  std::string unit_;
  int decimals_;
};

// Push = do something.
class Action : public Item {
 public:
  Action(std::string label, std::function<void(Ui &)> fn, std::function<std::string()> val = nullptr)
      : Item(std::move(label)), fn_(std::move(fn)), val_(std::move(val)) {}
  std::string value() const override { return val_ ? val_() : ""; }
  void press(Ui &ui) override { fn_(ui); }

 private:
  std::function<void(Ui &)> fn_;
  std::function<std::string()> val_;
};

class Page;
// Push = open another page (the "composite" part).
class Link : public Item {
 public:
  Link(std::string label, Page *page, std::function<std::string()> val = nullptr)
      : Item(std::move(label)), page_(page), val_(std::move(val)) {}
  std::string value() const override { return val_ ? val_() : ">"; }
  void press(Ui &ui) override;

 private:
  Page *page_;  // not owned: the Ui owns all pages
  std::function<std::string()> val_;
};

// ---------------------------------------------------------------- pages
class Page {
 public:
  virtual ~Page() = default;
  virtual std::string title() const = 0;
  virtual void draw(Canvas &c, const UiLive &l, Ui &ui) = 0;
  virtual void turn(int /*d*/, Ui & /*ui*/) {}
  virtual void press(Ui & /*ui*/) {}
  virtual bool longPress(Ui & /*ui*/) { return false; }  // encoder held 0.6 s; true = used
  virtual bool back(Ui & /*ui*/) { return false; }  // true = handled here (don't leave the page)
  virtual void enter(Ui & /*ui*/) {}                // the page was opened
  virtual void leave(Ui & /*ui*/) {}                // the page was closed
  virtual bool keepAwake() const { return false; }  // true = the screen may not go off by itself
  virtual bool holdsJack() const { return false; }  // true = pauses a drift loop: close it when the screen goes off
};

// A list of items with a cursor. Child classes can draw a live header above the list.
class MenuPage : public Page {
 public:
  explicit MenuPage(std::string title) : title_(std::move(title)) {}
  std::string title() const override { return title_; }
  void draw(Canvas &c, const UiLive &l, Ui &ui) override;
  void turn(int d, Ui &ui) override;
  void press(Ui &ui) override;
  bool back(Ui &ui) override;
  void enter(Ui &) override { editing_ = false; }
  // v3.52 the same page for the phone app
  void drawFor(Canvas &c, const UiLive &l, Ui &ui, ToolView &v);
  void use(Ui &ui, const std::string &label, int d);

  // Adds an item; the page takes ownership. Returns a plain pointer for showIf(...) chaining.
  Item *add(std::unique_ptr<Item> item) {
    items_.push_back(std::move(item));
    return items_.back().get();
  }

 protected:
  // Draws above the list from y, returns the height used (0 = no header).
  virtual int header(Canvas & /*c*/, const UiLive & /*l*/, int /*y*/) { return 0; }

 private:
  std::vector<Item *> visibleItems() const;
  std::string title_;
  std::vector<std::unique_ptr<Item>> items_;
  int sel_ = 0, top_ = 0;
  bool editing_ = false;
  ToolView *view_ = nullptr;
};

// ---------------------------------------------------------------- the UI itself
class Ui {
 public:
  Ui(UiHost &host, patch::Settings &settings);
  ~Ui();  // defined in ui.cpp, where all the page classes are known

  // Inputs (already debounced, from the encoder and buttons)
  void turn(int detents);
  void press();  // encoder push (on release)
  bool longPress();  // encoder held 0.6 s: true = the page used it
  void back();   // SW12 (bottom button)
  void home();   // back to the home screen
  void menu();   // SW13 (top button): open the menu, or close it again
  enum class Tool : uint8_t { None, Calibration, Sweep, Monitor, OctDrift, KeyDrift, Thermal, Quick, Warmup, Adaptive };
  void openTool(Tool t);  // from the web page
  // v3.23: straight to the home page of CV 1..8 (0..7). note = shown at the top for two seconds
  void showOutput(int cv, const std::string &note = "");

  void draw(Canvas &c, const UiLive &l);
  // v3.52: one of the tools (openTool) for the phone app: what its page says and which lines it has
  Tool tool() const;  // the one that is open, None = another page
  void drawTool(Canvas &c, const UiLive &l, ToolView &v);  // draw() that also writes it down
  void useTool(const std::string &label, int d);  // d = 0: push that line, else turn its value
  void warn(int oscMask) { warn_ = oscMask; }  // v3.41: bit 0 / 1 = oscillator 1 / 2 is out of tune, 0 = fine again

  // Used by pages and items
  void push(Page *p);
  void pop();
  Page *current() const { return stack_.back(); }
  UiHost &host() { return host_; }
  patch::Settings &settings() { return s_; }
  void changed() { host_.settingsChanged(s_); }  // call after any change to settings()
  Page *outputPage(int i) const { return outPages_[i]; }
  Page *mainMenu() const { return main_; }
  Page *tunerPage() const { return tuner_; }
  Page *bankPage() const { return bank_; }
  Page *savePage() const { return save_; }
  Page *recordPage() const { return record_; }
  Page *calPage() const { return cal_; }
  Page *sweepPage() const { return sweep_; }
  Page *monitorPage() const { return monitor_; }
  Page *octPage() const { return oct_; }
  Page *driftPage() const { return drift_; }
  Page *midiPage() const { return midi_; }
  Page *panelPage() const { return panel_; }
  Page *seqPage() const { return seq_; }

  // Shared drawing helpers
  static void titleBar(Canvas &c, const std::string &title, const UiLive &l);
  static constexpr int TITLE_H = 26;

 private:
  bool dismiss();
  int warn_ = 0;
  void build();
  UiHost &host_;
  patch::Settings &s_;
  std::vector<std::unique_ptr<Page>> pages_;  // owns every page
  std::vector<Page *> stack_;                 // open pages, home at the bottom
  Page *home_ = nullptr, *main_ = nullptr, *tuner_ = nullptr, *drift_ = nullptr, *midi_ = nullptr, *seq_ = nullptr,
       *drums_ = nullptr, *panel_ = nullptr, *bank_ = nullptr, *save_ = nullptr, *record_ = nullptr, *cal_ = nullptr, *sweep_ = nullptr,
       *monitor_ = nullptr, *oct_ = nullptr, *keyDrift_ = nullptr, *thermal_ = nullptr, *quick_ = nullptr, *warm_ = nullptr, *adapt_ = nullptr;
  Page *outPages_[patch::NUM_MODULES] = {};
};

// Small helpers, also used by the firmware
std::string noteName(int midiNote);  // 60 -> "C4"
std::string fmt(const char *f, double v);
