#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace patch;

// ================================================================ helpers
std::string fmt(const char *f, double v) {
  char b[32];
  snprintf(b, sizeof(b), f, v);
  return b;
}

std::string noteName(int n) {
  static const char *names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  if (n < 0) n = 0;
  return std::string(names[n % 12]) + std::to_string(n / 12 - 1);
}

static std::string volts(float v) { return fmt("%+.2f V", v); }

// Turns a list of C strings into the vector<string> a Choice wants.
template <size_t N>
static std::vector<std::string> names(const char *const (&arr)[N], size_t count = N) {
  return std::vector<std::string>(arr, arr + (count < N ? count : N));
}

// A small LED-like dot. state -1 = nothing, 0 = off, 1 = on.
static void dot(Canvas &c, int x, int y, int state, uint16_t on = col::GOOD) {
  if (state < 0) return;
  c.fillCircle(x, y, 5, state ? on : col::LINE);
}

// Horizontal bar for a voltage in [lo, hi]; bipolar bars grow from the middle.
static void vbar(Canvas &c, int x, int y, int w, int h, float v, float lo, float hi, uint16_t colr) {
  c.fillRect(x, y, w, h, col::LINE);
  float f0 = lo < 0 ? 0.5f : 0.0f;
  float f = (v - lo) / (hi - lo);
  f = f < 0 ? 0 : (f > 1 ? 1 : f);
  int a = x + (int)(f0 * w), b = x + (int)(f * w);
  if (b < a) std::swap(a, b);
  c.fillRect(a, y, b - a + 1, h, colr);
}

static uint16_t modeColour(OutMode m) {
  switch (m) {
    case OutMode::Lfo:
    case OutMode::LfoGated: return col::LFO;
    case OutMode::Envelope: return col::ENV;
    case OutMode::Gate:
    case OutMode::Velocity:
    case OutMode::ModWheel: return col::MIDI;
    case OutMode::Fixed: return col::TEXT;
    default: return col::DIM;
  }
}

// Short text for an output's setting, used in lists and on the home page.
static std::string outSummary(const OutCfg &o) {
  switch (o.mode) {
    case OutMode::Lfo: return std::string(SHAPE_NAMES[o.shape]) + " " + fmt(o.rate < 10 ? "%.2f" : "%.1f", o.rate) + "Hz";
    case OutMode::LfoGated: return "gated " + fmt(o.rate < 10 ? "%.2f" : "%.1f", o.rate) + "Hz";
    case OutMode::Envelope: return "ADSR <" + std::string(TRIG_NAMES[o.trigger]);
    case OutMode::Gate: return "gate <" + std::string(TRIG_NAMES[o.trigger]);
    case OutMode::Velocity: return "vel <" + std::string(TRIG_NAMES[o.trigger]);
    case OutMode::ModWheel: return "mod wheel";
    case OutMode::Fixed: return volts(o.fixedV);
    default: return "off";
  }
}

// ================================================================ items
std::string Choice::value() const {
  int i = get_();
  return (i >= 0 && i < (int)names_.size()) ? names_[i] : "?";
}

void Choice::change(int d) {
  int n = (int)names_.size();
  int i = get_() + d;
  i = i < 0 ? 0 : (i >= n ? n - 1 : i);  // stop at the ends (no wrap-around surprises)
  set_(i);
}

std::string Number::value() const {
  char f[12];
  snprintf(f, sizeof(f), "%%.%df", decimals_);
  std::string s = fmt(f, get_());
  return unit_.empty() ? s : s + " " + unit_;
}

void Number::change(int d) {
  float v = get_();
  if (scale_ == Scale::Log) v *= std::pow(1.0f + step_, (float)d);
  else v += step_ * d;
  v = v < min_ ? min_ : (v > max_ ? max_ : v);
  if (scale_ == Scale::Linear) v = std::round(v / step_) * step_;  // no 0.30000001 values
  set_(v);
}

void Link::press(Ui &ui) { ui.push(page_); }

// ================================================================ menu page
std::vector<Item *> MenuPage::visibleItems() const {
  std::vector<Item *> v;
  for (auto &it : items_)
    if (it->visible()) v.push_back(it.get());
  return v;
}

void MenuPage::turn(int d, Ui &ui) {
  auto v = visibleItems();
  if (v.empty()) return;
  if (sel_ >= (int)v.size()) sel_ = (int)v.size() - 1;
  if (editing_) {
    // Turning fast (3+ clicks in one frame) changes values 4x faster.
    v[sel_]->change(d >= 3 || d <= -3 ? d * 4 : d);
    ui.changed();
    return;
  }
  sel_ += d;
  sel_ = sel_ < 0 ? 0 : (sel_ >= (int)v.size() ? (int)v.size() - 1 : sel_);
}

void MenuPage::press(Ui &ui) {
  auto v = visibleItems();
  if (v.empty()) return;
  if (sel_ >= (int)v.size()) sel_ = (int)v.size() - 1;
  if (v[sel_]->editable()) editing_ = !editing_;  // push once = change, push again = done
  else v[sel_]->press(ui);
}

bool MenuPage::back(Ui &) {
  if (editing_) {  // first Back only stops editing
    editing_ = false;
    return true;
  }
  return false;
}

void MenuPage::draw(Canvas &c, const UiLive &l, Ui &) {
  c.clear(col::BG);
  Ui::titleBar(c, title_, l);
  int y = Ui::TITLE_H + 2;
  y += header(c, l, y);

  auto v = visibleItems();
  if (sel_ >= (int)v.size()) sel_ = v.empty() ? 0 : (int)v.size() - 1;
  const int rowH = 22, rows = (Canvas::H - y) / rowH;
  // Scroll so the cursor is always on screen.
  if (sel_ < top_) top_ = sel_;
  if (sel_ >= top_ + rows) top_ = sel_ - rows + 1;
  if (top_ > (int)v.size() - rows) top_ = std::max(0, (int)v.size() - rows);

  for (int r = 0; r < rows && top_ + r < (int)v.size(); r++) {
    Item *it = v[top_ + r];
    int ry = y + r * rowH;
    bool selected = top_ + r == sel_;
    if (selected) {
      c.fillRect(0, ry, Canvas::W, rowH, col::PANEL);
      c.fillRect(0, ry, 4, rowH, col::ACCENT);
    }
    c.text(12, ry + 3, it->label(), selected ? col::ACCENT : col::TEXT);
    std::string val = it->value();
    int vw = Canvas::textW(val.c_str(), Font::Small);
    int vx = Canvas::W - 10;
    if (selected && editing_) {  // the value being changed sits in a blue box
      c.fillRect(vx - vw - 6, ry + 1, vw + 12, rowH - 2, col::EDIT);
      c.text(vx, ry + 3, val, col::BLACK, Font::Small, Align::Right);
    } else {
      c.text(vx, ry + 3, val, it->valueColour(), Font::Small, Align::Right);
    }
    if (it->dot) dot(c, vx - vw - 16, ry + rowH / 2, it->dot(l));
  }
  // Scroll bar when the list is longer than the screen.
  if ((int)v.size() > rows) {
    int h = (Canvas::H - y) * rows / (int)v.size();
    int sy = y + (Canvas::H - y - h) * top_ / std::max(1, (int)v.size() - rows);
    c.fillRect(Canvas::W - 3, sy, 3, h, col::LINE);
  }
}

void Ui::titleBar(Canvas &c, const std::string &title, const UiLive &l) {
  c.fillRect(0, 0, Canvas::W, TITLE_H, col::PANEL);
  c.hline(0, TITLE_H - 1, Canvas::W, col::LINE);
  c.text(8, 5, title, col::TEXT);
  // Right side: temperature, WiFi, clock
  int x = Canvas::W - 6;
  if (!l.clock.empty()) x = c.text(x, 5, l.clock, col::DIM, Font::Small, Align::Right) - Canvas::textW(l.clock.c_str(), Font::Small) - 8;
  // WiFi: 3 bars when connected, a cross-like dim mark when off
  int bx = x - 14;
  for (int b = 0; b < 3; b++) {
    uint16_t cc = l.wifi == UiLive::Wifi::Connected ? (l.wifiPowerSave ? col::WARN : col::GOOD)
                  : l.wifi == UiLive::Wifi::Connecting ? col::DIM : col::LINE;
    c.fillRect(bx + b * 5, 18 - b * 4, 3, 4 + b * 4, cc);
  }
  x = bx - 8;
  if (l.shtOk) c.text(x, 5, fmt("%.1fC", l.tempC), col::DIM, Font::Small, Align::Right);
}

// ================================================================ the pages
// ---------------------------------------------------------------- home
// 8 tiles, one per CV output, plus the two V/oct outputs. Turn = pick a tile, push = open it.
class HomePage : public Page {
 public:
  std::string title() const override { return "SYNTHPATCH"; }
  void turn(int d, Ui &) override {
    sel_ += d;
    sel_ = sel_ < -1 ? -1 : (sel_ > NUM_OUT - 1 ? NUM_OUT - 1 : sel_);
  }
  void press(Ui &ui) override { ui.push(sel_ < 0 ? ui.mainMenu() : ui.outputPage(sel_)); }

  void draw(Canvas &c, const UiLive &l, Ui &ui) override {
    c.clear(col::BG);
    Ui::titleBar(c, sel_ < 0 ? "SYNTHPATCH  - push: menu" : "SYNTHPATCH", l);
    const Settings &s = ui.settings();
    const int tw = 78, th = 72, x0 = 2, y0 = Ui::TITLE_H + 3;
    for (int i = 0; i < NUM_OUT; i++) {
      int x = x0 + (i % 4) * (tw + 1), y = y0 + (i / 4) * (th + 2);
      const OutCfg &o = s.out[i];
      bool muted = l.mutes & (1 << i);
      c.fillRect(x, y, tw, th, col::PANEL);
      if (i == sel_) {
        c.rect(x, y, tw, th, col::ACCENT);
        c.rect(x + 1, y + 1, tw - 2, th - 2, col::ACCENT);
      }
      c.text(x + 5, y + 3, "CV" + std::to_string(i + 1), col::TEXT);
      c.text(x + 34, y + 3, OUT_JACK[i], col::DIM);
      if (usesTrigger(o.mode)) dot(c, x + tw - 9, y + 10, (l.trig >> i) & 1);
      c.text(x + 5, y + 21, OUT_MODE_SHORT[(int)o.mode], modeColour(o.mode));
      if (muted) c.text(x + tw - 5, y + 21, "MUTE", col::BAD, Font::Small, Align::Right);
      c.text(x + 5, y + 38, fmt("%+.2f", l.cv[i]), col::TEXT);
      vbar(c, x + 5, y + th - 12, tw - 10, 6, l.cv[i], outMin(i), outMax(i), muted ? col::LINE : modeColour(o.mode));
    }
    // V/oct outputs
    int y = y0 + 2 * (th + 2) + 1;
    for (int o = 0; o < 2; o++) {
      int x = 2 + o * 159, w = 157, h = Canvas::H - y - 2;
      c.fillRect(x, y, w, h, col::PANEL);
      c.text(x + 5, y + 3, o == 0 ? "V/OCT A J23" : "V/OCT B J22", col::TEXT);
      const UiLive::Drift &d = l.drift[o];
      if (s.voct[o] == VoctFunc::Drift) {
        bool holding = d.hold && !d.paused;
        c.text(x + w - 5, y + 3, d.paused ? "TUNING" : (holding ? "HOLD" : "FREE"), holding ? col::GOOD : col::WARN,
               Font::Small, Align::Right);
        c.text(x + 5, y + 21, d.signal ? fmt("%.2f Hz", d.hz) : std::string("no signal"), d.signal ? col::TEXT : col::DIM);
        if (d.signal && d.targetHz > 0) c.text(x + w - 5, y + 21, fmt("%+.1fct", d.errCents), col::DIM, Font::Small, Align::Right);
      } else {
        int v = s.voct[o] == VoctFunc::Voice1 ? 0 : 1;
        c.text(x + w - 5, y + 3, v ? "MIDI v2" : "MIDI v1", col::MIDI, Font::Small, Align::Right);
        c.text(x + 5, y + 21, noteName(l.voiceNote[v]) + "  " + volts(l.voctV[o]), col::TEXT);
        dot(c, x + w - 10, y + 29, l.voiceGate[v] ? 1 : 0, col::MIDI);
      }
    }
  }

 private:
  int sel_ = -1;  // -1 = nothing selected, push opens the main menu
};

// ---------------------------------------------------------------- one CV output
// A menu page with a live "scope" of the output above the settings.
class OutputPage : public MenuPage {
 public:
  OutputPage(Ui &ui, int i) : MenuPage("CV" + std::to_string(i + 1) + " (" + OUT_JACK[i] + ")"), i_(i) {
    Settings &s = ui.settings();
    OutCfg *o = &s.out[i];  // the lambdas below keep this pointer; the Settings live forever
    auto is = [o](std::initializer_list<OutMode> ms) {
      return [o, ms = std::vector<OutMode>(ms)]() {
        for (OutMode m : ms)
          if (o->mode == m) return true;
        return false;
      };
    };
    using S = Number::Scale;
    add(std::make_unique<Choice>("Mode", names(OUT_MODE_NAMES), [o] { return (int)o->mode; },
                                 [o](int v) { o->mode = (OutMode)v; }));
    add(std::make_unique<Choice>("Trigger", names(TRIG_NAMES), [o] { return (int)o->trigger; },
                                 [o](int v) { o->trigger = (uint8_t)v; }))
        ->showIf([o] { return usesTrigger(o->mode); });
    auto lfo = is({OutMode::Lfo, OutMode::LfoGated});
    add(std::make_unique<Choice>("Shape", names(SHAPE_NAMES), [o] { return (int)o->shape; },
                                 [o](int v) { o->shape = (uint8_t)v; }))->showIf(lfo);
    add(std::make_unique<Number>("Rate", [o] { return o->rate; }, [o](float v) { o->rate = v; }, 0.01f, 50.0f, 0.06f,
                                 S::Log, "Hz", 2))->showIf(lfo);
    add(std::make_unique<Number>("Depth (peak)", [o] { return o->depth; }, [o](float v) { o->depth = v; }, 0.0f, 5.0f,
                                 0.1f, S::Linear, "V", 1))->showIf(lfo);
    add(std::make_unique<Number>("Offset", [o] { return o->offset; }, [o](float v) { o->offset = v; }, -5.0f, 5.0f,
                                 0.1f, S::Linear, "V", 1))->showIf(lfo);
    auto env = is({OutMode::Envelope});
    add(std::make_unique<Number>("Attack", [o] { return o->attack; }, [o](float v) { o->attack = v; }, 0.001f, 10.0f,
                                 0.12f, S::Log, "s", 3))->showIf(env);
    add(std::make_unique<Number>("Decay", [o] { return o->decay; }, [o](float v) { o->decay = v; }, 0.001f, 10.0f,
                                 0.12f, S::Log, "s", 3))->showIf(env);
    add(std::make_unique<Number>("Sustain", [o] { return o->sustain * 100; }, [o](float v) { o->sustain = v / 100; },
                                 0.0f, 100.0f, 2.0f, S::Linear, "%", 0))->showIf(env);
    add(std::make_unique<Number>("Release", [o] { return o->release; }, [o](float v) { o->release = v; }, 0.001f,
                                 10.0f, 0.12f, S::Log, "s", 3))->showIf(env);
    add(std::make_unique<Number>("Peak", [o] { return o->peak; }, [o](float v) { o->peak = v; }, 0.0f, 10.0f, 0.1f,
                                 S::Linear, "V", 1))->showIf(env);
    add(std::make_unique<Number>("Voltage", [o] { return o->fixedV; }, [o](float v) { o->fixedV = v; }, outMin(i),
                                 outMax(i), 0.05f, S::Linear, "V", 2))->showIf(is({OutMode::Fixed}));
    add(std::make_unique<Action>("Mute", [i](Ui &u) { u.host().toggleMute(i); }, nullptr))->dot =
        [i](const UiLive &l) { return (l.mutes >> i) & 1; };
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    // Keep the last 200 values (10 s at 20 frames/s) in a ring buffer and draw them.
    hist_[head_] = l.cv[i_];
    head_ = (head_ + 1) % N;
    const int x0 = 6, w = N, h = 46;
    c.fillRect(x0, y, w, h, col::PANEL);
    float lo = outMin(i_), hi = outMax(i_);
    int zero = y + h - 1 - (int)((0 - lo) / (hi - lo) * (h - 1));
    c.hline(x0, zero, w, col::LINE);
    int prevY = -1;
    for (int k = 0; k < N; k++) {
      float v = hist_[(head_ + k) % N];
      int py = y + h - 1 - (int)((v - lo) / (hi - lo) * (h - 1));
      if (prevY >= 0) c.line(x0 + k - 1, prevY, x0 + k, py, col::LFO);
      prevY = py;
    }
    int tx = x0 + w + 10;
    c.text(tx, y + 2, volts(l.cv[i_]), col::TEXT);
    c.text(tx, y + 20, l.mutes & (1 << i_) ? "MUTED" : (OUT_BIPOLAR[i_] ? "-5..+5 V" : "0..10 V"),
           l.mutes & (1 << i_) ? col::BAD : col::DIM);
    dot(c, Canvas::W - 14, y + 10, (l.trig >> i_) & 1);
    return h + 4;
  }

 private:
  static constexpr int N = 200;
  int i_;
  float hist_[N] = {};
  int head_ = 0;
};

// ---------------------------------------------------------------- gates
class GatesPage : public MenuPage {
 public:
  explicit GatesPage(Ui &ui) : MenuPage("Gates -> triggers") {
    Settings &s = ui.settings();
    for (int i = 0; i < NUM_OUT; i++) {
      OutCfg *o = &s.out[i];
      Item *it = add(std::make_unique<Choice>("CV" + std::to_string(i + 1) + " trigger", names(TRIG_NAMES),
                                              [o] { return (int)o->trigger; }, [o](int v) { o->trigger = (uint8_t)v; }));
      it->dot = [i](const UiLive &l) { return (l.trig >> i) & 1; };
    }
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    // The 8 gate jacks, live. GATE n is the jack above CV n.
    for (int g = 0; g < 8; g++) {
      int x = 6 + g * 39;
      c.text(x, y + 2, "G" + std::to_string(g + 1), col::DIM);
      dot(c, x + 27, y + 10, (l.gates >> g) & 1, col::WARN);
    }
    c.hline(0, y + 22, Canvas::W, col::LINE);
    return 25;
  }
};

// ---------------------------------------------------------------- outputs list
class OutputsPage : public MenuPage {
 public:
  explicit OutputsPage(Ui &ui) : MenuPage("Outputs") {
    for (int i = 0; i < NUM_OUT; i++) {
      const OutCfg *o = &ui.settings().out[i];
      add(std::make_unique<Link>("CV" + std::to_string(i + 1) + " " + OUT_JACK[i], ui.outputPage(i),
                                 [o] { return outSummary(*o); }));
    }
  }
};

// ---------------------------------------------------------------- MIDI
class MidiPage : public MenuPage {
 public:
  explicit MidiPage(Ui &ui) : MenuPage("MIDI") {
    Settings &s = ui.settings();
    MidiCfg *m = &s.midi;
    std::vector<std::string> chans = {"All"};
    for (int c = 1; c <= 16; c++) chans.push_back(std::to_string(c));
    using S = Number::Scale;
    add(std::make_unique<Choice>("Channel", chans, [m] { return (int)m->channel; }, [m](int v) { m->channel = v; }));
    add(std::make_unique<Choice>("Voices", std::vector<std::string>{"1 (mono)", "2 (poly)"},
                                 [m] { return m->voices - 1; }, [m](int v) { m->voices = v + 1; }));
    for (int o = 0; o < 2; o++) {
      VoctFunc *f = &s.voct[o];
      add(std::make_unique<Choice>(o == 0 ? "V/oct A (J23)" : "V/oct B (J22)", names(VOCT_FUNC_NAMES),
                                   [f] { return (int)*f; }, [f](int v) { *f = (VoctFunc)v; }));
    }
    add(std::make_unique<Number>("0 V note", [m] { return (float)m->zeroNote; },
                                 [m](float v) { m->zeroNote = (uint8_t)v; }, 0, 96, 1, S::Linear, "", 0));
    add(std::make_unique<Number>("Bend range", [m] { return (float)m->bendRange; },
                                 [m](float v) { m->bendRange = (uint8_t)v; }, 0, 12, 1, S::Linear, "semi", 0));
    add(std::make_unique<Choice>("Add drift corr.", std::vector<std::string>{"No", "Yes"},
                                 [m] { return (int)m->driftCorr; }, [m](int v) { m->driftCorr = v; }));
    zero_ = &m->zeroNote;
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    for (int v = 0; v < 2; v++) {
      int x = 6 + v * 110;
      bool active = v < l.voices;
      c.text(x, y + 2, "v" + std::to_string(v + 1), active ? col::DIM : col::LINE);
      c.text(x + 24, y + 2, active ? noteName(l.voiceNote[v]) : std::string("-"), active ? col::TEXT : col::LINE);
      dot(c, x + 70, y + 10, active ? (l.voiceGate[v] ? 1 : 0) : -1, col::MIDI);
    }
    c.text(Canvas::W - 6, y + 2, "mod " + std::to_string(l.modWheel), col::DIM, Font::Small, Align::Right);
    c.text(6, y + 20, "0 V = " + noteName(*zero_) + "   msgs " + std::to_string(l.midiMessages % 100000), col::DIM);
    c.hline(0, y + 39, Canvas::W, col::LINE);
    return 42;
  }

 private:
  const uint8_t *zero_;
};

// ---------------------------------------------------------------- drift hold
class DriftPage : public MenuPage {
 public:
  explicit DriftPage(Ui &ui) : MenuPage("Drift hold") {
    for (int ch = 0; ch < 2; ch++) {
      std::string n = ch == 0 ? "Osc 1 " : "Osc 2 ";
      // The Hold/Free state lives in the drift loop, not in Settings: read it from the live
      // values the page last saw, write it through the host.
      add(std::make_unique<Choice>(n + "mode", std::vector<std::string>{"Free", "Hold"},
                                   [this, ch] { return last_.drift[ch].hold ? 1 : 0; },
                                   [this, ch, &ui](int v) {
                                     last_.drift[ch].hold = v;
                                     ui.host().driftSetHold(ch, v == 1);
                                   }));
      add(std::make_unique<Action>(n + "hold nearest note", [ch](Ui &u) { u.host().driftSnap(ch); },
                                   [this, ch] {
                                     const UiLive::Drift &d = last_.drift[ch];
                                     if (!d.signal || d.hz <= 0) return std::string("");
                                     return noteName((int)std::lround(69 + 12 * std::log2(d.hz / 440.0)));
                                   }));
      add(std::make_unique<Action>(n + "hold this exact Hz", [ch](Ui &u) { u.host().driftLock(ch); }, nullptr));
      add(std::make_unique<Number>(n + "speed", [this, ch] { return last_.drift[ch].gain * 100; },
                                   [this, ch, &ui](float v) {
                                     last_.drift[ch].gain = v / 100;
                                     ui.host().driftSetGain(ch, v / 100);
                                   },
                                   1, 100, 0.25f, Number::Scale::Log, "%/s", 1));
      add(std::make_unique<Action>(n + "reset corr.", [ch](Ui &u) { u.host().driftResetCorr(ch); }, nullptr));
    }
    add(std::make_unique<Choice>("SW3 range", std::vector<std::string>{"0..10 V", "-5..+5 V"},
                                 [this] { return last_.bipolar ? 1 : 0; },
                                 [this, &ui](int v) {
                                   last_.bipolar = v;
                                   ui.host().setBipolar(v == 1);
                                 }));
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    last_ = l;
    for (int ch = 0; ch < 2; ch++) {
      const UiLive::Drift &d = l.drift[ch];
      int ry = y + ch * 36;
      c.text(6, ry, ch == 0 ? "J26>J23" : "J28>J22", col::DIM);
      if (d.external) {
        c.text(76, ry, "MIDI plays this V/oct", col::MIDI);
        continue;
      }
      c.text(76, ry, d.signal ? fmt("%.3f Hz", d.hz) : std::string("no signal"), d.signal ? col::TEXT : col::DIM);
      c.text(Canvas::W - 6, ry, d.paused ? "TUNING" : (d.hold ? "HOLD" : "FREE"), d.hold ? col::GOOD : col::WARN,
             Font::Small, Align::Right);
      std::string tgt = d.targetHz > 0 ? noteName((int)std::lround(69 + 12 * std::log2(d.targetHz / 440.0))) : "-";
      c.text(76, ry + 16, "-> " + tgt + "  err " + fmt("%+.2f", d.errCents) + "  corr " + fmt("%+.1f", d.corrV * 1200),
             d.clamped ? col::BAD : col::DIM);
    }
    c.hline(0, y + 70, Canvas::W, col::LINE);
    return 73;
  }

 private:
  UiLive last_;
};

// ---------------------------------------------------------------- tuner
// Pick a note (or Auto), play the oscillator into IN L or IN R, turn its knob until the
// meter is in the middle and the box turns green.
class TunerPage : public Page {
 public:
  std::string title() const override { return std::string("Tuner  ") + (input_ ? "IN R (J28)" : "IN L (J26)"); }

  void enter(Ui &ui) override {
    good_ = 0;
    ui.host().tunerOpen(input_);
  }
  void leave(Ui &ui) override {
    ui.host().tunerLeds(-1);
    // Tuned to the note? Then the drift loop holds exactly that note from now on.
    ui.host().tunerClose(input_, inTune() ? lastTargetHz_ : 0);
  }
  void turn(int d, Ui &) override {
    target_ += d;  // -1 = Auto, 0..11 = C..B
    target_ = target_ < -1 ? -1 : (target_ > 11 ? 11 : target_);
    good_ = 0;
  }
  void press(Ui &ui) override {  // switch input L <-> R
    leave(ui);
    input_ ^= 1;
    enter(ui);
  }

  void draw(Canvas &c, const UiLive &l, Ui &ui) override {
    c.clear(col::BG);
    Ui::titleBar(c, title(), l);
    const UiLive::Input &in = l.in[input_];
    static const char *nn[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

    // Target choice on the left
    c.text(10, 34, "target", col::DIM);
    c.text(10, 52, target_ < 0 ? "Auto" : nn[target_], col::ACCENT, Font::Big);

    if (!in.valid) {
      c.text(Canvas::W / 2 + 40, 70, "no signal", col::DIM, Font::Big, Align::Center);
      c.text(Canvas::W / 2, 200, std::string("patch the oscillator into ") + (input_ ? "IN R" : "IN L"), col::DIM,
             Font::Small, Align::Center);
      good_ = 0;
      ui.host().tunerLeds(0);
      hint(c, l);
      return;
    }

    // Which note are we nearest to? midi = 69 + 12 * log2(f / 440)
    double midi = 69.0 + 12.0 * std::log2(in.hz / 440.0);
    int note;
    if (target_ < 0) {
      note = (int)std::lround(midi);
    } else {  // the target note's octave that is nearest to what we hear
      double oct = std::round((midi - target_) / 12.0);
      note = target_ + 12 * (int)oct;
    }
    double targetHz = 440.0 * std::pow(2.0, (note - 69) / 12.0);
    double cents = 1200.0 * std::log2(in.hz / targetHz);
    lastTargetHz_ = (float)targetHz;

    // Count good readings in a row (a new reading arrives every 0.25 s)
    if (in.seq != lastSeq_) {
      lastSeq_ = in.seq;
      good_ = std::fabs(cents) < 3.0 ? good_ + 1 : 0;
    }

    c.text(200, 34, "hearing", col::DIM, Font::Small, Align::Center);
    c.text(200, 52, noteName(note), col::TEXT, Font::Big, Align::Center);
    c.text(200, 92, fmt("%.2f Hz", in.hz), col::DIM, Font::Small, Align::Center);
    c.text(10, 92, fmt("%.2f Hz", targetHz), col::DIM);

    // Meter: -50 .. +50 cents
    const int mx = 20, mw = Canvas::W - 40, my = 130, mh = 26, mid = mx + mw / 2;
    c.fillRect(mx, my, mw, mh, col::PANEL);
    c.fillRect(mid - mw * 3 / 100, my, mw * 6 / 100 + 1, mh, rgb(20, 70, 40));  // +-3 cents zone
    for (int t : {-50, -25, -10, 0, 10, 25, 50}) {
      int x = mid + t * mw / 100;
      c.vline(x, my + mh, t == 0 ? 8 : 5, col::DIM);
    }
    c.text(mx, my + mh + 8, "-50", col::DIM);
    c.text(mx + mw, my + mh + 8, "+50", col::DIM, Font::Small, Align::Right);
    double cl = cents < -50 ? -50 : (cents > 50 ? 50 : cents);
    int nx = mid + (int)(cl * mw / 100);
    uint16_t nc = std::fabs(cents) < 3 ? col::GOOD : (std::fabs(cents) < 15 ? col::WARN : col::BAD);
    c.fillRect(nx - 2, my - 6, 5, mh + 12, nc);

    // Big result box
    const int by = 178, bh = 42;
    bool ok = inTune();
    if (ok) {
      c.fillRect(20, by, Canvas::W - 40, bh, col::GOOD);
      c.text(Canvas::W / 2, by + 3, "IN TUNE", col::BLACK, Font::Big, Align::Center);
    } else {
      c.rect(20, by, Canvas::W - 40, bh, nc);
      std::string s = fmt("%+.1f ct", cents) + (cents < 0 ? "  tune UP" : "  tune DOWN");
      c.text(Canvas::W / 2, by + 13, s, nc, Font::Small, Align::Center);
    }

    // The 8 mute LEDs show the same: middle two = in tune, left = flat, right = sharp.
    int mask;
    if (ok) mask = 0x18;
    else {
      int idx = (int)std::lround(3.5 + cl / 10.0);
      idx = idx < 0 ? 0 : (idx > 7 ? 7 : idx);
      mask = 1 << idx;
    }
    ui.host().tunerLeds(mask);
    hint(c, l);
  }

 private:
  bool inTune() const { return good_ >= 3; }  // 3 readings in a row within 3 cents (~0.75 s)
  void hint(Canvas &c, const UiLive &l) {
    const UiLive::Drift &d = l.drift[input_];
    std::string h = "turn: note  push: L/R  back: done";
    if (d.paused) h = "hold paused  |  " + h;
    c.text(Canvas::W / 2, Canvas::H - 17, h, col::DIM, Font::Small, Align::Center);
  }
  int input_ = 0;   // 0 = IN L (J26), 1 = IN R (J28)
  int target_ = 0;  // C
  int good_ = 0;
  uint32_t lastSeq_ = 0;
  float lastTargetHz_ = 0;
};

// ---------------------------------------------------------------- screen + WiFi
class ScreenPage : public MenuPage {
 public:
  explicit ScreenPage(Ui &ui) : MenuPage("Screen") {
    ScreenCfg *sc = &ui.settings().screen;
    add(std::make_unique<Number>("Brightness", [sc] { return (float)sc->brightness; },
                                 [sc](float v) { sc->brightness = (uint8_t)v; }, 10, 100, 10, Number::Scale::Linear,
                                 "%", 0));
    add(std::make_unique<Choice>("Turn off after", names(AUTO_OFF_NAMES), [sc] { return (int)sc->autoOff; },
                                 [sc](int v) { sc->autoOff = v; }));
    add(std::make_unique<Choice>("Rotate 180", std::vector<std::string>{"No", "Yes"}, [sc] { return (int)sc->flip; },
                                 [sc](int v) { sc->flip = v; }));
    add(std::make_unique<Action>("Turn screen off now", [](Ui &u) { u.host().screenOff(); }, nullptr));
  }

 protected:
  int header(Canvas &c, const UiLive &, int y) override {
    c.text(6, y + 2, "Any button or turn wakes it up again.", col::DIM);
    c.text(6, y + 18, "Hold SW13 (lower button) = off / on.", col::DIM);
    c.hline(0, y + 37, Canvas::W, col::LINE);
    return 40;
  }
};

class WifiPage : public MenuPage {
 public:
  explicit WifiPage(Ui &ui) : MenuPage("WiFi") {
    WifiMode *w = &ui.settings().wifi;
    add(std::make_unique<Choice>("WiFi", names(WIFI_MODE_NAMES), [w] { return (int)*w; },
                                 [w](int v) { *w = (WifiMode)v; }));
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    const char *st = l.wifi == UiLive::Wifi::Connected ? "connected" : l.wifi == UiLive::Wifi::Connecting ? "connecting" : "off";
    c.text(6, y + 2, std::string("Status: ") + st, col::TEXT);
    if (l.wifi == UiLive::Wifi::Connected) c.text(6, y + 18, l.ip + "   " + std::to_string(l.rssi) + " dBm", col::DIM);
    c.text(6, y + 40, "Power save: still reachable, slower,", col::DIM);
    c.text(6, y + 56, "OTA may stall. Off: no web/OTA.", col::DIM);
    c.text(6, y + 72, "The log keeps recording in every mode.", col::GOOD);
    c.hline(0, y + 92, Canvas::W, col::LINE);
    return 95;
  }
};

// ---------------------------------------------------------------- info
class InfoPage : public Page {
 public:
  std::string title() const override { return "Info"; }
  void draw(Canvas &c, const UiLive &l, Ui &) override {
    c.clear(col::BG);
    Ui::titleBar(c, title(), l);
    int y = Ui::TITLE_H + 6;
    auto row = [&](const std::string &k, const std::string &v) {
      c.text(10, y, k, col::DIM);
      c.text(130, y, v, col::TEXT);
      y += 19;
    };
    row("firmware", l.fw);
    uint32_t up = l.uptimeS;
    row("uptime", std::to_string(up / 86400) + "d " + std::to_string(up / 3600 % 24) + "h " + std::to_string(up / 60 % 60) + "m");
    row("log", std::to_string(l.logRecords) + " records since boot");
    row("flash", std::to_string(l.flashUsedKB) + " / " + std::to_string(l.flashTotalKB) + " KB");
    row("SD card", l.sd ? "yes, copy of the log" : "no");
    row("temperature", l.shtOk ? fmt("%.2f C", l.tempC) : std::string("no sensor"));
    row("humidity", l.shtOk ? fmt("%.1f %%RH", l.rh) : std::string("-"));
    row("WiFi", l.wifi == UiLive::Wifi::Connected ? l.ip : std::string("not connected"));
    row("engine tick", std::to_string(l.tickUs) + " us (of 1000)");
    row("time", l.clock.empty() ? std::string("not set yet (NTP)") : l.clock);
  }
};

// ================================================================ Ui
Ui::Ui(UiHost &host, Settings &settings) : host_(host), s_(settings) { build(); }
Ui::~Ui() = default;

void Ui::build() {
  // make<T>(...) creates a page, hands ownership to pages_, returns a plain pointer to it.
  auto make = [this](std::unique_ptr<Page> p) {
    pages_.push_back(std::move(p));
    return pages_.back().get();
  };
  home_ = make(std::make_unique<HomePage>());
  for (int i = 0; i < NUM_OUT; i++) outPages_[i] = make(std::make_unique<OutputPage>(*this, i));
  Page *outputs = make(std::make_unique<OutputsPage>(*this));
  Page *gates = make(std::make_unique<GatesPage>(*this));
  Page *midi = make(std::make_unique<MidiPage>(*this));
  tuner_ = make(std::make_unique<TunerPage>());
  Page *drift = make(std::make_unique<DriftPage>(*this));
  Page *screen = make(std::make_unique<ScreenPage>(*this));
  Page *wifi = make(std::make_unique<WifiPage>(*this));
  Page *info = make(std::make_unique<InfoPage>());

  auto main = std::make_unique<MenuPage>("Menu");
  main->add(std::make_unique<Link>("Outputs (LFO / ENV)", outputs));
  main->add(std::make_unique<Link>("Gates", gates));
  main->add(std::make_unique<Link>("MIDI", midi, [this] {
    return std::to_string(s_.midi.voices) + (s_.midi.voices > 1 ? " voices" : " voice");
  }));
  main->add(std::make_unique<Link>("Tuner", tuner_));
  main->add(std::make_unique<Link>("Drift hold", drift));
  main->add(std::make_unique<Link>("Screen", screen));
  main->add(std::make_unique<Link>("WiFi", wifi, [this] { return std::string(WIFI_MODE_NAMES[(int)s_.wifi]); }));
  main->add(std::make_unique<Link>("Info", info));
  main_ = make(std::move(main));

  stack_.push_back(home_);
}

void Ui::push(Page *p) {
  stack_.push_back(p);
  p->enter(*this);
}

void Ui::pop() {
  if (stack_.size() <= 1) return;  // home stays
  Page *p = stack_.back();
  stack_.pop_back();
  p->leave(*this);
}

void Ui::turn(int d) { current()->turn(d, *this); }
void Ui::press() { current()->press(*this); }
void Ui::back() {
  if (!current()->back(*this)) pop();
}
void Ui::home() {
  while (stack_.size() > 1) pop();
}

void Ui::draw(Canvas &c, const UiLive &l) { current()->draw(c, l, *this); }
