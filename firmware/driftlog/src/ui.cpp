#include "brand.h"
#include "ui.h"
#include "joins.h"

#include "patchio.h"  // cleanName
#include "presets.h"
#include "rhythm.h"

#include "scale.h"

#include "vcocal.h"
#include "vcosweep.h"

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

static uint16_t modeColour(OutMode m) {
  switch (m) {
    case OutMode::Lfo:
    case OutMode::LfoGated:
    case OutMode::Noise:
    case OutMode::Wobble:
    case OutMode::SampleHold: return col::LFO;
    case OutMode::Envelope: return col::ENV;
    case OutMode::Gate:
    case OutMode::Velocity:
    case OutMode::MidiPitch:
    case OutMode::Quantizer:
    case OutMode::ModWheel: return col::MIDI;
    case OutMode::Fixed: return col::TEXT;
    case OutMode::Clock:
    case OutMode::SeqPitch:
    case OutMode::Euclid:
    case OutMode::Drums:
    case OutMode::Logic: return col::ACCENT;
    default: return col::DIM;
  }
}

// Short text for an output's setting, used in lists and on the home page.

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
  if (scale_ == Scale::Log) {
    float nv = v * std::pow(1.0f + step_, (float)d);
    // Whole numbers (ms): round, and always move at least 1, or 1 ms * 1.12 would stay 1 ms.
    if (decimals_ == 0) {
      nv = std::round(nv);
      if (nv == std::round(v)) nv = std::round(v) + d;
    }
    v = nv;
  } else {
    v += step_ * d;
  }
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
  if (view_) c.writeDown = &view_->texts;
  y += header(c, l, y);
  c.writeDown = nullptr;

  auto v = visibleItems();
  if (view_) {
    view_->title = title_;
    view_->top = Ui::TITLE_H + 2;
    view_->height = y - view_->top;
    for (Item *it : v) view_->lines.push_back({it->label(), it->value(), it->editable()});
  }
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
      c.text(vx, ry + 3, val, col::INK, Font::Small, Align::Right);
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

void MenuPage::drawFor(Canvas &c, const UiLive &l, Ui &ui, ToolView &v) {
  v = ToolView{};
  view_ = &v;
  draw(c, l, ui);
  view_ = nullptr;
}
// The app says which line by its name: the lines may have moved since it looked
void MenuPage::use(Ui &ui, const std::string &label, int d) {
  for (Item *it : visibleItems()) {
    if (it->label() != label) continue;
    if (!d) {
      if (!it->editable()) it->press(ui);
    } else if (it->editable()) {
      it->change(d);
      ui.changed();
    }
    return;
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
}

// ================================================================ the pages
// ---------------------------------------------------------------- home
// One output at a time, big. Turn = the next output (CV1..CV8, then V/oct A and B),
// push = its settings. Each CV output has its own gate (GATE n above CV n), so the gate
// is shown and set together with the output.
// v3.25: "REC in 3" while the drum recorder waits for the downbeat, "REC 5" = the 5th beat
static std::string recText(const UiLive &l) {
  if (l.noteRec == 1) return "REC wait " + std::to_string(l.noteBeat);
  if (l.noteRec == 2) return "count " + std::to_string(l.noteBeat);
  if (l.noteRec) return "REC " + std::to_string(l.noteBar) + "." + std::to_string(l.noteBeat);  // bar.beat
  return l.rec == 1 ? "REC in " + std::to_string(l.recBeat) : "REC " + std::to_string(l.recBeat + 1);
}

// v3.38 the name of a source that goes straight to a CV jack
static std::string jackSourceName(const ExtraCfg &x) {
  switch ((JackKind)x.jackKind) {
    case JackKind::Gate: return TRIG_NAMES[x.jackSrc % TRIG_COUNT];
    case JackKind::Value: return MOD_SRC_NAMES[x.jackSrc % (int)ModSrc::COUNT];
    case JackKind::Unused: return "nothing";
    case JackKind::VoctCopy: return x.jackSrc & 1 ? "copy of V/oct B" : "copy of V/oct A";
    default: return "";
  }
}

static const char *shortFunc(BtnFunc f) {
  static const char *const N[] = {"mute", "gate", "latch", "reset", "run", "tap", "trsp", "next", "prev", "trsp", "view", "trig", "drum", "rec", "bank+", "bank-"};
  static_assert(sizeof(N) / sizeof(N[0]) == (int)BtnFunc::COUNT, "a short name per function");
  return N[(int)f % (int)BtnFunc::COUNT];
}
// The modules, jacks and drums that a trigger works on: "Envelope CV 1, Envelope CV 5"
static std::string listeners(Settings &s, uint8_t trig) {
  std::string r;
  auto more = [&](const std::string &t) { r += (r.empty() ? "" : ", ") + t; };
  for (int m = 0; m < NUM_MODULES; m++) {
    bool yes = false;
    for (int in : {joins::inTrig(m), joins::inB(m), joins::inRetrig(m)}) {
      yes |= joins::first(s, in) == trig && joins::takes(s, in, trig);
      for (const JoinCfg &j : s.join) yes |= j.to == in + 1 && j.src == trig;
    }
    if (!yes) continue;
    std::string name = OUT_MODE_NAMES[(int)s.module(m).mode];
    for (int j = 0; j < NUM_OUT; j++)
      if (!s.extra[j].jackKind && jackModule(s.port[j].jackMod) == m) {
        name += " CV " + std::to_string(j + 1);
        break;
      }
    more(name);
  }
  for (int j = 0; j < NUM_OUT; j++)
    if (s.extra[j].jackKind == (uint8_t)JackKind::Gate && s.extra[j].jackSrc == trig) more("CV " + std::to_string(j + 1));
  return r;
}
// What a button or a gate input does, in words. n = 0..7
static std::string funcText(BtnFunc f, int n) {
  const std::string nr = std::to_string(n + 1);
  return f == BtnFunc::DrumPad ? "Plays drum " + nr : f == BtnFunc::Mute ? "Mutes CV " + nr
       : f == BtnFunc::Select ? "Shows CV " + nr : std::string(BTN_FUNC_NAMES[(int)f % (int)BtnFunc::COUNT]);
}

// ---------------------------------------------------------------- jacks and buttons (v3.66)
// Back on a CV opens it with only the gate and the button that belong to that CV (v3.67), on V/oct
// with only that jack. From Live, or from the menu, it shows the whole panel. Turn = the next one, push = change it. While you choose, nothing happens to the sound: the new
// function starts when you push again. A press on a panel button brings the cursor to that button.
class PanelPage : public Page {
 public:
  enum { CV = 0, VOCT = NUM_OUT, GATE = VOCT + 2, BUTTON = GATE + NUM_OUT, ITEMS = BUTTON + NUM_OUT };
  std::string title() const override { return "Jacks and buttons"; }
  void select(int k) { sel_ = k < 0 || k >= ITEMS ? 0 : k; }
  // jack 0..7 = only GATE and button n, 8 / 9 = only V/oct A / B, -1 = all
  void only(int jack) {
    only_ = jack;
    sel_ = jack < 0 ? 0 : jack < VOCT ? GATE + jack : jack;
  }
  int onlyJack() const { return only_; }
  bool editing() const { return edit_; }
  void enter(Ui &) override { edit_ = 0, first_ = true; }
  void turn(int d, Ui &ui) override {
    if (!edit_) {
      if (only_ < 0) sel_ = std::min(ITEMS - 1, std::max(0, sel_ + d));
      else if (only_ < VOCT) sel_ = (d > 0 ? BUTTON : GATE) + only_;
      return;
    }
    if (edit_ == 2) {  // how far a Transpose goes
      semis_ = std::min(24, std::max(-24, semis_ + d));
      return;
    }
    const int n = sel_ < GATE ? (int)VoctFunc::COUNT : (int)BtnFunc::COUNT;
    draft_ = ((draft_ + d) % n + n) % n;
  }
  void press(Ui &ui) override {
    Settings &s = ui.settings();
    if (sel_ < VOCT) return ui.push(ui.outputPage(cvPage(s, sel_)));  // the mode is its first line
    if (!edit_) {
      draft_ = sel_ < GATE ? (int)s.voct[sel_ - VOCT] : (int)cfg(s).func;
      edit_ = 1;
      return;
    }
    if (sel_ < GATE) s.voct[sel_ - VOCT] = (VoctFunc)draft_;
    else {
      ButtonCfg &b = cfg(s);
      const BtnFunc f = (BtnFunc)draft_;
      if (edit_ == 1 && (f == BtnFunc::Transpose || f == BtnFunc::TransposeLatch)) {
        semis_ = b.semis;
        edit_ = 2;
        return;
      }
      if (edit_ == 2) b.semis = (int8_t)semis_;
      b.func = f;
    }
    edit_ = 0;
    ui.changed();
  }
  bool back(Ui &) override {
    if (!edit_) return false;
    edit_ = 0;  // cancel: nothing was changed yet
    return true;
  }

  void draw(Canvas &c, const UiLive &l, Ui &ui) override {
    Settings &s = ui.settings();
    // (not on the first frame: a button that is already on wasn't pressed just now)
    if (!edit_ && !first_)
      for (int n = 0; n < NUM_OUT; n++)
        if (((l.buttons & ~was_) >> n & 1) && (only_ < 0 || only_ == n)) sel_ = BUTTON + n;
    was_ = l.buttons, first_ = false;

    c.clear(col::BG);
    if (only_ >= 0) return drawOne(c, l, s);
    Ui::titleBar(c, title(), l);
    static constexpr int X = 34, W = 36, VX = 46, VW = 136, Y_CV = 32, Y_VOCT = 72, Y_GATE = 99, Y_BTN = 137;
    c.text(2, Y_CV + 1, "CV", col::DIM), c.text(2, Y_VOCT + 1, "V/oct", col::DIM);
    c.text(2, Y_GATE + 1, "Gate", col::DIM), c.text(2, Y_BTN + 1, "Btn", col::DIM);
    auto frame = [&](int k, int x, int y, int w) {
      const uint16_t fc = edit_ ? col::EDIT : col::TEXT;
      if (sel_ == k) c.rect(x - 1, y - 1, w + 2, 20, fc), c.rect(x - 2, y - 2, w + 4, 22, fc);
    };
    auto cell = [&](int k, int n, int y, bool on, uint16_t colour, const std::string &f, uint16_t fc) {
      const int x = X + n * W, w = W - 4;
      if (on) c.fillRect(x, y, w, 18, colour);
      else c.rect(x, y, w, 18, col::LINE);
      frame(k, x, y, w);
      c.text(x + w / 2, y + 1, std::to_string(n + 1), on ? col::INK : col::TEXT, Font::Small, Align::Center);
      c.text(x + w / 2, y + 20, f.substr(0, 4), sel_ == k ? col::TEXT : fc, Font::Small, Align::Center);
    };
    for (int n = 0; n < NUM_OUT; n++) {
      const bool mute = l.mutes >> n & 1;
      cell(CV + n, n, Y_CV, false, col::ACCENT, mute ? "mute" : cvShort(s, n), mute ? col::BAD : col::DIM);
      const BtnFunc g = s.gateFn[n].func;
      cell(GATE + n, n, Y_GATE, l.gates >> n & 1, col::GOOD,
           g == BtnFunc::None && listeners(s, n).empty() ? "-" : shortFunc(g), col::DIM);
      cell(BUTTON + n, n, Y_BTN, l.buttons >> n & 1, col::EDIT, shortFunc(s.button[n].func), col::DIM);
    }
    for (int o = 0; o < 2; o++) {
      const int x = VX + o * VW, w = VW - 4;
      c.rect(x, Y_VOCT, w, 18, col::LINE);
      frame(VOCT + o, x, Y_VOCT, w);
      c.text(x + 5, Y_VOCT + 1, (o ? "B " : "A ") + std::string(VOCT_FUNC_NAMES[(int)s.voct[o] % (int)VoctFunc::COUNT]),
             col::TEXT);
    }

    // below: the one you are on, in full
    c.hline(0, 176, Canvas::W, col::LINE);
    std::string name, what, more;
    if (sel_ < VOCT) {
      name = "CV " + std::to_string(sel_ + 1), what = cvText(s, sel_, more);
    } else if (sel_ < GATE) {
      name = sel_ == VOCT ? "V/oct A" : "V/oct B";
      what = VOCT_FUNC_NAMES[(edit_ ? draft_ : (int)s.voct[sel_ - VOCT]) % (int)VoctFunc::COUNT];
    } else {
      const bool gate = sel_ < BUTTON;
      const int n = gate ? sel_ - GATE : sel_ - BUTTON;
      name = (gate ? "Gate " : "Button ") + std::to_string(n + 1);
      what = funcText(edit_ ? (BtnFunc)draft_ : cfg(s).func, n);
      const std::string to = listeners(s, gate ? n : TRIG_BTN1 + n);
      more = to.empty() ? "triggers nothing" : "triggers " + to;
    }
    if (edit_ == 2) more = semisText();
    c.text(4, 182, name + ": ", col::TEXT);
    c.text(4 + ((int)name.size() + 2) * 8, 182, what, edit_ == 1 ? col::EDIT : col::TEXT);
    c.text(4, 200, more.substr(0, 39), edit_ == 2 ? col::EDIT : col::DIM);
    c.text(4, 221, edit_ ? "push = keep   back = cancel" : sel_ < VOCT ? "push = its settings" : "push = change", col::DIM);
  }

 private:
  // One CV: its gate and its button, each in a block that lights up while it is on
  void drawOne(Canvas &c, const UiLive &l, Settings &s) {
    const bool voct = only_ >= VOCT;
    const std::string nr = std::to_string(only_ + 1);
    Ui::titleBar(c, voct ? (only_ == VOCT ? "V/oct A" : "V/oct B") : "CV " + nr, l);
    auto block = [&](int k, int y, bool on, uint16_t colour, const std::string &name, const std::string &what, const std::string &more) {
      const bool mine = sel_ == k;
      c.rect(6, y, Canvas::W - 12, 78, mine ? edit_ ? col::EDIT : col::TEXT : col::LINE);
      if (mine) c.rect(7, y + 1, Canvas::W - 14, 76, edit_ ? col::EDIT : col::TEXT);
      if (on) c.fillRect(14, y + 8, 80, 20, colour);
      c.text(20, y + 10, name, on ? col::INK : col::DIM);
      c.text(20, y + 33, what, mine && edit_ == 1 ? col::EDIT : col::TEXT);
      c.text(20, y + 54, more.substr(0, 35), mine && edit_ == 2 ? col::EDIT : col::DIM);
    };
    if (voct) {
      const int f = edit_ ? draft_ : (int)s.voct[only_ - VOCT];
      block(only_, 36, false, col::GOOD, "plays", VOCT_FUNC_NAMES[f % (int)VoctFunc::COUNT], "");
    } else
      for (int b = 0; b < 2; b++) {
        const int k = (b ? BUTTON : GATE) + only_;
        const ButtonCfg &g = b ? s.button[only_] : s.gateFn[only_];
        const bool mine = sel_ == k;
        const std::string to = listeners(s, b ? TRIG_BTN1 + only_ : only_);
        block(k, b ? 122 : 36, (b ? l.buttons : l.gates) >> only_ & 1, b ? col::EDIT : col::GOOD, (b ? "Button " : "Gate ") + nr,
              funcText(mine && edit_ ? (BtnFunc)draft_ : g.func, only_),
              mine && edit_ == 2 ? semisText() : to.empty() ? "triggers nothing" : "triggers " + to);
      }
    c.text(8, 214, edit_ ? "push = keep   back = cancel" : "push = change", col::DIM);
  }
  std::string semisText() const {
    return "how far: " + std::string(semis_ > 0 ? "+" : "") + std::to_string(semis_) + " semitones";
  }
  int only_ = -1;
  ButtonCfg &cfg(Settings &s) const { return sel_ < BUTTON ? s.gateFn[sel_ - GATE] : s.button[sel_ - BUTTON]; }
  // The module that a CV jack plays (-1 = none), and the settings page that goes with the jack
  static int moduleOn(const Settings &s, int jack) {
    return s.extra[jack].jackKind ? -1 : jackModule(s.port[jack].jackMod);
  }
  static int cvPage(const Settings &s, int jack) {
    const int m = moduleOn(s, jack);
    return m < 0 ? jack : m;
  }
  static std::string cvShort(const Settings &s, int jack) {
    const ExtraCfg &x = s.extra[jack];
    for (int d = 0; d < NUM_PADS; d++)
      if (drumJack(s, d) == jack) return "dr" + std::to_string(d + 1);
    if (x.jackKind) return (JackKind)x.jackKind == JackKind::Gate ? "gate" : (JackKind)x.jackKind == JackKind::Unused ? "-" : "val";
    const int m = moduleOn(s, jack);
    return m < 0 || s.module(m).mode == OutMode::Off ? "-" : OUT_MODE_SHORT[(int)s.module(m).mode];
  }
  static std::string cvText(Settings &s, int jack, std::string &more) {
    if (s.extra[jack].jackKind) return jackSourceName(s.extra[jack]);
    const int m = moduleOn(s, jack);
    if (m < 0) return "nothing";
    const OutCfg &o = s.module(m);
    if (m != jack) more = "from module " + std::to_string(m + 1);
    if (usesTrigger(o.mode)) more += (more.empty() ? "" : ", ") + std::string("started by ") + TRIG_NAMES[o.trigger % TRIG_COUNT];
    return OUT_MODE_NAMES[(int)o.mode];
  }
  int sel_ = 0;
  int edit_ = 0;       // 0 = no, 1 = choosing the function, 2 = the interval of a Transpose
  int draft_ = 0, semis_ = 12;
  uint8_t was_ = 0;    // the buttons in the last frame
  bool first_ = true;
};

// ---------------------------------------------------------------- the drum grid (v3.65, a page of its own since v3.67)
// Menu > Sequencers > Drum grid. A row per drum, a column per step. Turn = step, push = a hit on or
// off, hold = the next drum. The jacks and the recording are on the next line of that menu.
class DrumGridPage : public Page {
 public:
  std::string title() const override { return "Drum grid"; }
  void turn(int d, Ui &ui) override {
    const int n = drumLen(ui);
    step_ = ((step_ + d) % n + n) % n;
  }
  void press(Ui &ui) override {
    Settings &s = ui.settings();
    if (step_ >= drumLen(ui)) step_ = 0;
    uint8_t &b = patHits(s, pattern(s))[lane_][step_ >> 3];
    b ^= 1 << (step_ & 7);
    if (b >> (step_ & 7) & 1) s.drum.on = 1;  // the first hit starts the drum sequencer
    ui.changed();
  }
  bool longPress(Ui &) override {
    lane_ = (lane_ + 1) % NUM_PADS;
    return true;
  }
  void draw(Canvas &c, const UiLive &l, Ui &ui) override {
    Settings &s = ui.settings();
    playing_ = l.drumStep >= 0 ? l.drumPat : -1;
    c.clear(col::BG);
    const int p = pattern(s), len = patSteps(s, p) < 1 ? 1 : patSteps(s, p);
    const auto &hit = patHits(s, p);
    if (step_ >= len) step_ = 0;  // another pattern, and a shorter one
    // 16 steps fit on the screen: the ones around the cursor
    const int first = step_ / 16 * 16;
    std::string head = "DRUMS  pattern " + std::to_string(p + 1);
    if (len > 16) head += "  steps " + std::to_string(first + 1) + "-" + std::to_string(std::min(len, first + 16));
    c.text(8, 22, head, col::TEXT);
    const char *state = !s.drum.on ? "off" : l.clockRunning ? "plays" : "stopped";
    c.text(Canvas::W - 8, 22, state, s.drum.on && l.clockRunning ? col::GOOD : col::DIM, Font::Small, Align::Right);
    const int x0 = 44, y0 = 42, w = 17, h = 18;
    for (int d = 0; d < NUM_PADS; d++) {
      const int y = y0 + d * h, jack = drumJack(s, d);
      const bool on = l.drumOut >> d & 1, mine = d == lane_;
      if (on) c.fillRect(4, y, 36, h - 2, col::ACCENT);
      c.text(8, y, std::to_string(d + 1), on ? col::INK : mine ? col::ACCENT : col::TEXT);
      if (jack >= 0) c.text(20, y, ">" + std::to_string(jack + 1), on ? col::INK : col::DIM);
      for (int k = 0; k < 16 && first + k < len; k++) {
        const int at = first + k, x = x0 + k * w;
        const bool x1 = hit[d][at >> 3] >> (at & 7) & 1, now = at == l.drumStep;
        if (x1) c.fillRect(x, y, w - 3, h - 3, now ? col::ACCENT : col::TEXT);
        else c.fillRect(x, y, w - 3, h - 3, now ? col::LINE : k % 4 ? col::PANEL : col::LINE);
        if (mine && at == step_) c.rect(x - 1, y - 1, w - 1, h - 1, col::EDIT), c.rect(x - 2, y - 2, w + 1, h + 1, col::EDIT);
      }
    }
    c.text(8, 190, "drum " + std::to_string(lane_ + 1) + "  step " + std::to_string(step_ + 1), col::EDIT);
    if (l.rec) c.text(Canvas::W - 8, 190, recText(l), col::BAD, Font::Small, Align::Right);
    bool out = false;
    for (int d = 0; d < NUM_PADS; d++) out |= drumJack(s, d) >= 0 || !listeners(s, TRIG_DSEQ1 + d).empty();
    c.text(8, 208, out ? "push = on / off   hold = next drum" : "no CV jacks yet: see the Drums menu", out ? col::DIM : col::WARN);
  }

 private:
  int lane_ = 0, step_ = 0;  // the drum and the step that the encoder is on
  int playing_ = -1;          // the pattern that plays, -1 = it stands still
  int pattern(const Settings &s) const { return playing_ >= 0 ? playing_ : s.bank.pattern; }
  int drumLen(Ui &ui) const {
    const int n = patSteps(ui.settings(), pattern(ui.settings()));
    return n < 1 ? 1 : n > DRUM_STEPS ? DRUM_STEPS : n;
  }
};

class HomePage : public Page {
 public:
  static constexpr int BANK = NUM_OUT + 2;  // v3.29: the patch bank, after the 8 CV outs and 2 V/oct outs
  static constexpr int LIVE = BANK + 1;      // v3.65: what the gates and buttons do now
  static constexpr int ITEMS = BANK + 2;
  std::string title() const override { return BRAND_NAME; }
  void turn(int d, Ui &ui) override {
    if (edit_) {  // editing the picture: the encoder changes the highlighted part
      editTurn(d, ui.settings().module(mod_));
      ui.changed();  // heard straight away (saved to flash a few seconds after the last turn)
      return;
    }
    // From left to right: Live, CV 1..8, V/oct A and B, patches. It stops at both ends (v3.67)
    const int p = std::min(ITEMS - 1, std::max(0, place() + d));
    sel_ = p ? p - 1 : LIVE;
  }
  void press(Ui &ui) override {
    if (sel_ == BANK) return ui.push(ui.bankPage());
    if (sel_ == LIVE) return openPanel(ui);
    if (sel_ < NUM_OUT) {
      // Envelope / LFO: push = edit the picture. Every push moves on to the next part
      // (attack -> decay -> sustain -> release -> done). Back = cancel. Other modes: settings.
      const int m = module(ui);
      if (m < 0) return ui.push(ui.outputPage(sel_));  // nothing plugged in: choose something there
      OutCfg &o = ui.settings().module(m);
      int parts = editParts(o);
      if (!parts) {
        ui.push(ui.outputPage(m));
      } else if (!edit_) {
        mod_ = m;
        backup_ = o;  // a copy of the whole output, for "back = cancel"
        edit_ = 1;
      } else if (++edit_ > parts) {
        edit_ = 0;  // done
        msg_ = "saved";
        msgFrames_ = 25;
      }
      return;
    }
    // V/oct: short push = its settings (what it plays decides which page)
    VoctFunc f = ui.settings().voct[sel_ - NUM_OUT];
    ui.push(f == VoctFunc::Drift ? ui.driftPage() : voctSeq(f, sel_ - NUM_OUT) ? ui.seqPage()
            : voctModule(f) >= 0     ? ui.outputPage(voctModule(f)) : ui.midiPage());
  }
  // V/oct: long push = recenter. Measure the note that sounds now once and shift this jack so
  // it sits exactly on the nearest semitone (also under MIDI / the sequencer).
  bool longPress(Ui &ui) override {
    if (sel_ == LIVE) return false;
    if (sel_ == BANK) {  // v3.43
      ui.push(ui.savePage());
      return true;
    }
    if (sel_ < NUM_OUT) {  // CV: long push = all its settings (mode, gate, ...)
      if (edit_) return false;
      const int m = module(ui);
      ui.push(ui.outputPage(m < 0 ? sel_ : m));
      return true;
    }
    msg_ = ui.host().voctRecenter(sel_ - NUM_OUT) ? "recentered" : "no signal: can't measure";
    msgFrames_ = 50;  // ~2 s
    return true;
  }

  void draw(Canvas &c, const UiLive &l, Ui &ui) override {

    c.clear(col::BG);
    // Position dots along the top: which page you are looking at.
    if (noteFrames_ > 0) {  // the patch that was just opened
      noteFrames_--;
      c.text(8, 4, note_, col::ACCENT, Font::Small);
    } else
      for (int k = 0; k < ITEMS; k++) c.fillCircle(12 + k * 14, 12, k == place() ? 4 : 2, k == place() ? col::ACCENT : col::LINE);
    if (l.rec || l.noteRec) c.text(Canvas::W - 8, 4, recText(l), col::BAD, Font::Small, Align::Right);  // instead of the time
    else if (!l.clock.empty()) c.text(Canvas::W - 8, 4, l.clock, col::DIM, Font::Small, Align::Right);

    rec_ = l.rec, noteRec_ = l.noteRec;
    if (sel_ < NUM_OUT) {
      drawCv(c, l, ui.settings(), module(ui));
      lights(c, l);
    } else if (sel_ == LIVE) drawLive(c, l, ui.settings());
    else if (sel_ == BANK) {
      std::string a = ui.host().patchActive();
      c.text(10, 30, "PATCHES", col::TEXT, Font::Big);
      c.text(10, 92, "playing now", col::DIM, Font::Small);
      c.text(10, 112, a.empty() ? std::string("no patch") : a.substr(0, 30), col::ACCENT);
      c.text(10, 205, "push = open the patch bank", col::DIM, Font::Small);
      c.text(10, 185, "hold = save this patch", col::DIM, Font::Small);
    }
    else {
      int o = sel_ - NUM_OUT;
      drawVoct(c, l, ui.settings(), o);
      lights(c, l);
      // The recenter offset, and how to set it
      float off = l.drift[o].offsetV * 1200.0f;
      c.text(10, 205, std::fabs(off) >= 0.05f ? fmt("offset %+.1f ct", off) : std::string("hold push = recenter"), col::DIM,
             Font::Small);
    }
    if (msgFrames_ > 0) {
      msgFrames_--;
      if (sel_ < BANK) c.text(Canvas::W - 10, 205, msg_, col::ACCENT, Font::Small, Align::Right);
    }
  }

  // v3.23: a "Select its CV" button. An edit that was open is kept, like walking through it.
  void show(int cv, const std::string &note) {
    note_ = note;
    noteFrames_ = note.empty() ? 0 : 50;  // ~2 s
    edit_ = 0;
    if (sel_ == LIVE && note.empty()) return;  // v3.66: a button (no note), and Live shows the buttons: stay there
    sel_ = cv < 0 ? 0 : cv > NUM_OUT - 1 ? NUM_OUT - 1 : cv;
  }
  // Back while editing = cancel: the output goes back to how it was before the first push.
  bool back(Ui &ui) override {
    if (!edit_) {
      // While something records, Back is still about that. Else (v3.67): the gate and the button of this CV
      if (rec_) ui.host().drumRecord();
      else if (noteRec_) ui.push(ui.recordPage());
      else if (sel_ != BANK) openPanel(ui);
      return true;
    }
    ui.settings().module(mod_) = backup_;
    ui.changed();
    edit_ = 0;
    msg_ = "cancelled";
    msgFrames_ = 25;
    return true;
  }

 private:
  bool rec_ = false, noteRec_ = false;  // the drums / a sequencer record now
  int place() const { return sel_ == LIVE ? 0 : sel_ + 1; }  // counted from the left
  // On CV n: only GATE n and button n. On a V/oct jack: only that one. On Live: all of them, and it
  // starts at the gate or button that came last.
  void openPanel(Ui &ui) {
    auto *p = static_cast<PanelPage *>(ui.panelPage());
    p->only(sel_ < BANK ? sel_ : -1);
    if (sel_ == LIVE && last_ >= 0) p->select(PanelPage::GATE + last_);
    ui.push(p);
  }
  // The module that the selected jack plays, -1 = nothing. v3.28.2: normally that is module n on
  // jack n, but a cable on the web page can change it, and this page then still showed (and
  // edited) module n while another one came out of the jack.
  int module(Ui &ui) const {
    if (ui.settings().extra[sel_].jackKind) return -1;  // v3.38: a source straight to the jack
    return jackModule(ui.settings().port[sel_].jackMod);
  }
  std::string note_;
  int noteFrames_ = 0;
  // ---- v3.65 live: the panel as it is now. CV n, GATE n and button n are one column
  uint8_t gatesWas_ = 0, buttonsWas_ = 0;
  int last_ = -1;  // what came last: 0..7 a gate, 8..15 a button
  void drawLive(Canvas &c, const UiLive &l, Settings &s) {
    for (int n = 0; n < NUM_OUT; n++) {
      if ((l.gates & ~gatesWas_) >> n & 1) last_ = n;
      if ((l.buttons & ~buttonsWas_) >> n & 1) last_ = 8 + n;
    }
    gatesWas_ = l.gates, buttonsWas_ = l.buttons;
    const int w = Canvas::W / 8;
    c.text(4, 22, "CV out", col::DIM);
    c.text(4, 80, "Gate in", col::DIM);
    c.text(4, 138, "Buttons", col::DIM);
    auto cell = [&](int n, int y, bool on, uint16_t colour, const char *f) {
      const int x = n * w + 2;
      if (on) c.fillRect(x, y, w - 4, 20, colour);
      else c.rect(x, y, w - 4, 20, col::LINE);
      c.text(x + (w - 4) / 2, y + 2, std::to_string(n + 1), on ? col::INK : col::TEXT, Font::Small, Align::Center);
      if (f) c.text(x + (w - 4) / 2, y + 21, std::string(f).substr(0, 4), on ? colour : col::DIM, Font::Small, Align::Center);
    };
    for (int n = 0; n < NUM_OUT; n++) {
      // the voltage as a bar, from 0 V up or down
      const int x = n * w + 2, y = 40, h = 36;
      const float lo = outMin(n), hi = outMax(n);
      auto yOf = [&](float v) { return y + h - 2 - (int)((std::min(hi, std::max(lo, v)) - lo) / (hi - lo) * (h - 3)); };
      const int a = yOf(0), b = yOf(l.cv[n]);
      c.rect(x, y, w - 4, h, col::LINE);
      c.fillRect(x + 2, std::min(a, b), w - 8, std::abs(a - b) + 1, l.mutes >> n & 1 ? col::DIM : col::ACCENT);
      const BtnFunc g = s.gateFn[n].func;
      cell(n, 97, l.gates >> n & 1, col::GOOD, g == BtnFunc::None && listeners(s, n).empty() ? "-" : shortFunc(g));
      cell(n, 155, l.buttons >> n & 1, col::EDIT, shortFunc(s.button[n].func));
    }
    if (last_ < 0) {
      c.text(4, 204, "press a button to see what it does", col::DIM);
      c.text(4, 222, "push = change what they do", col::DIM);
      return;
    }
    const bool isGate = last_ < 8;
    const int n = last_ & 7;
    const BtnFunc f = isGate ? s.gateFn[n].func : s.button[n].func;
    c.text(4, 204, (isGate ? "Gate " : "Button ") + std::to_string(n + 1) + ": " + funcText(f, n), col::TEXT);
    const std::string to = listeners(s, isGate ? n : TRIG_BTN1 + n);
    c.text(4, 222, to.empty() ? std::string("push = change what they do") : ("triggers " + to).substr(0, 39), to.empty() ? col::DIM : col::ACCENT);
  }
  // On the pages of the outputs: gate 1..8 above button 1..8, as two rows of small lights at the bottom
  static void lights(Canvas &c, const UiLive &l) {
    for (int n = 0; n < NUM_OUT; n++) {
      const int x = n * (Canvas::W / 8) + 4;
      c.fillRect(x, 228, 32, 4, l.gates >> n & 1 ? col::GOOD : col::PANEL);
      c.fillRect(x, 234, 32, 4, l.buttons >> n & 1 ? col::EDIT : col::PANEL);
    }
  }
  // ---- the picture editor
  // Envelope: 1 attack, 2 decay, 3 sustain, 4 release. LFO: 1 rate (note length when synced),
  // 2 depth, 3 shape. 0 = this mode has nothing to edit in the picture.
  static int editParts(const OutCfg &o) {
    if (o.mode == OutMode::Envelope) return 4;
    if (o.mode == OutMode::Lfo || o.mode == OutMode::LfoGated) return 3;
    return 0;
  }
  // A time in seconds: one detent = 12 % longer/shorter, in whole ms, at least 1 ms per detent.
  static float stepTime(float sec, int d) {
    float ms = std::round(sec * 1000.0f), n = std::round(ms * std::pow(1.12f, (float)d));
    if (n == ms) n = ms + d;
    return std::min(10000.0f, std::max(1.0f, n)) / 1000.0f;
  }
  void editTurn(int d, OutCfg &o) {
    if (o.mode == OutMode::Envelope) {
      switch (edit_) {
        case 1: o.attack = stepTime(o.attack, d); break;
        case 2: o.decay = stepTime(o.decay, d); break;
        case 3: o.sustain = std::min(1.0f, std::max(0.0f, std::round(o.sustain * 50 + d) / 50)); break;  // 2 % steps
        case 4: o.release = stepTime(o.release, d); break;
      }
      return;
    }
    switch (edit_) {
      case 1:
        if (o.sync) o.div = (uint8_t)std::min(DIV_COUNT - 1, std::max(0, (int)o.div - d));  // right = faster
        else o.rate = std::min(50.0f, std::max(0.01f, o.rate * std::pow(1.06f, (float)d)));
        break;
      case 2: o.depth = std::min(5.0f, std::max(0.0f, std::round(o.depth * 10 + d) / 10)); break;
      case 3: o.shape = (uint8_t)((o.shape + 4 + (d > 0 ? 1 : -1)) % 4); break;
    }
  }
  // One CV output: a still picture of what it does (one LFO cycle, or the envelope shape)
  // and the one number you want to see.
  // i = the jack (its voltage and range), m = the module it plays (its settings and trigger)
  void drawCv(Canvas &c, const UiLive &l, const patch::Settings &s, int m) {
    static const OutCfg nothing = [] { OutCfg o; o.mode = OutMode::Off; return o; }();
    const int i = sel_;
    const OutCfg &o = m < 0 ? nothing : s.module(m);
    const RhythmCfg &r = s.rhythmOf(m < 0 ? i : m);
    const uint8_t jo = s.port[i].jackOut;
    if (!edit_ && (m != i || jo)) {
      static const char *OUTS[] = {"", " inverted", " EOR", " EOC"};
      c.text(Canvas::W - 12, 46, s.extra[i].jackKind ? jackSourceName(s.extra[i]) : m < 0 ? std::string("no cable") : "module " + std::to_string(m + 1) + OUTS[jo & 3], col::DIM,
             Font::Small, Align::Right);
    }
    bool muted = l.mutes & (1 << i);
    c.text(10, 22, "CV" + std::to_string(i + 1), col::TEXT, Font::Big);
    uint16_t mc = muted ? col::LINE : modeColour(o.mode);
    c.text(Canvas::W - 10, 30, muted ? std::string("MUTE") : std::string(OUT_MODE_NAMES[(int)o.mode]),
           muted ? col::BAD : mc, Font::Small, Align::Right);
    const int x0 = 12, y0 = 66, w = Canvas::W - 24, h = 92;  // the picture
    static constexpr int CURVE = 3;  // how thick the wave or envelope is, in pixels (v3.56.1)
    c.rect(x0 - 2, y0 - 2, w + 4, h + 4, col::LINE);
    bool trig = m >= 0 && (l.trig >> m) & 1;
    const float v = l.cv[i];

    if (o.mode == OutMode::Lfo || o.mode == OutMode::LfoGated) {
      // One cycle of the wave, scaled to the jack's range
      float lo = outMin(i), hi = outMax(i), mid = outCentre(i);
      auto yOf = [&](float volts) { return y0 + h - 1 - (int)((volts - lo) / (hi - lo) * (h - 1)); };
      c.hline(x0, yOf(mid), w, col::LINE);
      uint16_t wc = edit_ >= 2 ? col::ACCENT : mc;  // depth or shape being edited: the wave lights up
      int py = -1;
      for (int x = 0; x < w; x++) {
        float ph = (float)x / (w - 1), s = 0;
        switch (o.shape) {
          case 0: s = std::sin(6.2831853f * ph); break;
          case 1: s = ph < 0.5f ? 4 * ph - 1 : 3 - 4 * ph; break;
          case 2: s = 2 * ph - 1; break;
          default: s = ph < 0.5f ? 1 : -1; break;
        }
        int y = yOf(std::min(hi, std::max(lo, mid + o.offset + o.depth * s)));
        if (py >= 0) c.line(x0 + x - 1, py, x0 + x, y, wc, edit_ >= 2 ? CURVE + 1 : CURVE);
        py = y;
      }
      // The number: its rate, or the value being edited
      float hz = (edit_ && !o.sync) ? o.rate : l.hz[m];
      std::string big = hz >= 10 ? fmt("%.1f Hz", hz) : hz >= 1 ? fmt("%.2f Hz", hz) : fmt("%.3f Hz", hz);
      if (edit_ == 1 && o.sync) big = DIV_NAMES[o.div < DIV_COUNT ? o.div : DIV_DEFAULT];
      if (edit_ == 2) big = fmt("+-%.1f V", o.depth);
      if (edit_ == 3) big = SHAPE_NAMES[o.shape & 3];
      c.text(x0, 166, big, edit_ ? col::ACCENT : col::TEXT, Font::Big);
      if (edit_) {
        static const char *PART[4] = {"", "RATE", "DEPTH", "SHAPE"};
        c.text(x0, 210, std::string(PART[edit_]) + (edit_ < 3 ? ": turn, push = next" : ": turn, push = done"), col::DIM);
        c.text(Canvas::W - 12, 30 + 16, "back = cancel", col::DIM, Font::Small, Align::Right);
        return;
      }
      std::string sub = std::string(SHAPE_NAMES[o.shape & 3]) + fmt("  +-%.1f V", o.depth);
      if (o.sync) sub += std::string("  sync ") + DIV_NAMES[o.div < DIV_COUNT ? o.div : DIV_DEFAULT];
      if (o.mode == OutMode::LfoGated && o.trigger != TRIG_NONE) sub += std::string("  gate: ") + TRIG_NAMES[o.trigger % TRIG_COUNT];
      c.text(x0, 210, sub, col::DIM);
    } else if (o.mode == OutMode::Envelope) {
      // The ADSR shape. Attack, decay and release get a width that grows with the square root
      // of their time (so 5 ms and 2 s both stay visible); sustain gets a fixed quarter.
      float a = std::sqrt(o.attack), d = std::sqrt(o.decay), r = std::sqrt(o.release), sum = a + d + r;
      float k = sum > 0 ? 0.75f * (w - 1) / sum : 0;
      int xa = x0 + (int)(a * k), xd = xa + (int)(d * k), xs = xd + (w - 1) / 4, xr = x0 + w - 1;
      float peak = o.peak > 0.01f ? o.peak : 0.01f;
      auto yOf = [&](float volts) { return y0 + h - 1 - (int)(std::min(1.0f, std::max(0.0f, volts / peak)) * (h - 1)); };
      int ys = yOf(o.sustain * peak);
      // While editing, the part being changed is drawn thick in the accent colour, the rest dim.
      auto seg = [&](int part, int ax, int ay, int bx, int by) {
        bool on = edit_ == part;
        uint16_t sc = edit_ == 0 ? mc : on ? col::ACCENT : col::LINE;
        c.line(ax, ay, bx, by, sc, on ? CURVE + 1 : CURVE);
      };
      seg(1, x0, yOf(0), xa, yOf(peak));
      // v3.43: the natural curve in 8 short lines, fast first and then slower
      auto fall = [&](int part, int ax, int ay, int bx, int by) {
        if (!s.curveOf(m < 0 ? i : m)) return seg(part, ax, ay, bx, by);
        int px = ax, py = ay;
        for (int k = 1; k <= 8; k++) {
          const int nx = ax + (bx - ax) * k / 8, ny = k == 8 ? by : by + (int)((ay - by) * std::exp(-0.575f * k));
          seg(part, px, py, nx, ny);
          px = nx, py = ny;
        }
      };
      fall(2, xa, yOf(peak), xd, ys);
      seg(3, xd, ys, xs, ys);
      fall(4, xs, ys, xr, yOf(0));
      if (edit_) {
        static const char *PART[5] = {"", "ATTACK", "DECAY", "SUSTAIN", "RELEASE"};
        std::string val = edit_ == 1 ? fmt("%.0f ms", o.attack * 1000)
                          : edit_ == 2 ? fmt("%.0f ms", o.decay * 1000)
                          : edit_ == 3 ? fmt("%.0f %%", o.sustain * 100)
                                       : fmt("%.0f ms", o.release * 1000);
        c.text(x0, 166, val, col::ACCENT, Font::Big);
        c.text(x0, 210, std::string(PART[edit_]) + (edit_ < 4 ? ": turn, push = next" : ": turn, push = done"), col::DIM);
        c.text(Canvas::W - 12, 30 + 16, "back = cancel", col::DIM, Font::Small, Align::Right);
        return;
      }
      // The number: what triggers it (lit while the gate is high)
      dot(c, x0 + 8, 184, trig ? 1 : 0);
      std::string t = TRIG_NAMES[o.trigger % TRIG_COUNT];
      if (o.trigger == TRIG_CLOCK) t += std::string(" ") + DIV_NAMES[o.div < DIV_COUNT ? o.div : DIV_DEFAULT];
      c.text(x0 + 24, 166, t, trig ? col::ACCENT : col::TEXT, Font::Big);
      c.text(x0, 210,
             "A " + fmt("%.0f", o.attack * 1000) + "  D " + fmt("%.0f", o.decay * 1000) + "  S " +
                 fmt("%.0f%%", o.sustain * 100) + "  R " + fmt("%.0f ms", o.release * 1000),
             col::DIM);
    } else if (o.mode == OutMode::Euclid || o.mode == OutMode::Drums) {
      // v3.19: the pattern as a row of steps (filled = a hit, bright = an accent)
      int n = o.mode == OutMode::Euclid ? std::max(1, (int)r.steps) : rhythm::STEPS;
      int cw = std::max(4, w / n);
      for (int k = 0; k < n && k * cw < w; k++) {
        bool hit = o.mode == OutMode::Euclid ? rhythm::euclid(r.steps, r.hits, r.rotate, k)
                                             : rhythm::drumHit(r.voice, r.map, r.fill, k);
        bool acc = o.mode == OutMode::Drums && hit && rhythm::drumAccent(r.voice, r.map, k);
        int x = x0 + k * cw;
        if (hit) c.fillRect(x + 1, y0 + 20, cw - 2, h - 40, acc ? col::ACCENT : mc);
        else c.rect(x + 1, y0 + 20, cw - 2, h - 40, col::LINE);
      }
      dot(c, x0 + 8, 184, trig || (l.cv[i] > 0.5f) ? 1 : 0);
      std::string big = o.mode == OutMode::Euclid ? std::to_string(r.hits) + " in " + std::to_string(r.steps)
                                                  : std::string(rhythm::VOICE_NAMES[r.voice % rhythm::VOICES]);
      c.text(x0 + 24, 166, big, l.cv[i] > 0.5f ? col::ACCENT : col::TEXT, Font::Big);
      std::string sub = std::string(DIV_NAMES[o.div < DIV_COUNT ? o.div : DIV_DEFAULT]);
      if (o.mode == OutMode::Euclid && r.rotate) sub += "  rot " + std::to_string(r.rotate);
      if (o.mode == OutMode::Drums) sub += fmt("  map %.0f%%", r.map * 100) + fmt("  fill %.0f%%", r.fill * 100);
      if (r.chance < 1) sub += fmt("  %.0f%%", r.chance * 100);
      if (r.ratchet > 1) sub += "  x" + std::to_string(r.ratchet);
      c.text(x0, 210, sub, col::DIM);
    } else if (o.mode == OutMode::Logic) {
      rhythm::Op op = (rhythm::Op)(r.op % (int)rhythm::Op::COUNT);
      bool on = l.cv[i] > 0.5f;
      c.text(x0 + 4, y0 + 30, rhythm::OP_NAMES[(int)op], on ? col::ACCENT : mc, Font::Big);
      dot(c, x0 + 8, 184, on ? 1 : 0);
      std::string ins = std::string("A: ") + TRIG_NAMES[o.trigger % TRIG_COUNT];
      if (op <= rhythm::Op::Nor) ins += std::string("  B: ") + TRIG_NAMES[r.inB % TRIG_COUNT];
      if (op == rhythm::Op::Compare) ins = std::string("module ") + std::to_string(r.inB % NUM_MODULES + 1) + fmt(" > %.1f V", r.level);
      if (op == rhythm::Op::Bernoulli || op == rhythm::Op::BernoulliInv) ins += fmt("  %.0f%%", r.chance * 100);
      c.text(x0 + 24, 166, on ? "high" : "low", on ? col::ACCENT : col::TEXT, Font::Big);
      c.text(x0, 210, ins, col::DIM);
    } else {
      // Gate, clock, velocity, mod wheel, fixed, seq pitch, off: a bar of the voltage now
      float lo = outMin(i), hi = outMax(i);
      int zx = x0 + (int)((0 - lo) / (hi - lo) * (w - 1)), vx = x0 + (int)((std::min(hi, std::max(lo, v)) - lo) / (hi - lo) * (w - 1));
      c.fillRect(std::min(zx, vx), y0 + h / 2 - 12, std::abs(vx - zx) + 1, 24, mc);
      c.vline(zx, y0 + 10, h - 20, col::LINE);
      c.text(x0, 166, volts(v), col::TEXT, Font::Big);
      std::string sub;
      if (o.mode == OutMode::Clock) sub = std::string("every ") + DIV_NAMES[o.div < DIV_COUNT ? o.div : DIV_DEFAULT];
      else if (o.mode == OutMode::MidiPitch) sub = "MIDI voice " + std::to_string(std::max(0, voiceOfTrig(o.trigger)) + 1) + ", 1 V/oct";
      else if (o.mode == OutMode::Quantizer) {
        const ExtraCfg &x = s.extraOf(m);
        sub = std::string("notes of ") + (x.qscale ? std::string(scale::KEY_NAMES[x.qkey % 12]) + " " + scale::SCALE_NAMES[(x.qscale - 1) % scale::COUNT]
                                                   : std::string("the patch's scale"));
      } else if (o.mode == OutMode::Wobble) {
        sub = std::string(wobble::TYPE_NAMES[s.extraOf(m).wobble % (int)wobble::Type::COUNT]) + fmt("  %.0f ct", o.depth * 1200) + fmt("  %.2f Hz", o.rate);
      } else if (usesTrigger(o.mode)) sub = std::string("gate: ") + TRIG_NAMES[o.trigger % TRIG_COUNT];
      else if (o.mode == OutMode::SeqPitch) sub = "sequencer note, 1 V/oct";
      if (!sub.empty()) {
        dot(c, x0 + 8, 218, (o.mode == OutMode::Clock ? v > 0.1f : trig) ? 1 : 0);
        c.text(x0 + 24, 210, sub, col::DIM);
      }
    }
    if (o.mode == OutMode::Lfo || o.mode == OutMode::LfoGated || o.mode == OutMode::Envelope)
      c.text(Canvas::W - 12, 166 + 10, volts(v), col::DIM, Font::Small, Align::Right);
  }

  void drawVoct(Canvas &c, const UiLive &l, const Settings &s, int o) {
    c.text(10, 30, o == 0 ? "V/OCT A" : "V/OCT B", col::TEXT, Font::Big);
    if (const int sq = voctSeq(s.voct[o], o); sq == 2 && s.seq2.on) {  // v3.26: the live note is of sequencer 1
      c.text(Canvas::W - 10, 40, "SEQUENCER 2", col::ACCENT, Font::Small, Align::Right);
      const int st = l.seqStep2 >= 0 && l.seqStep2 < SEQ_MAX ? l.seqStep2 : 0;
      const uint8_t n = s.seq2.s.note[st];
      c.text(Canvas::W / 2, 100, n ? noteName(n) : "-", col::TEXT, Font::Big, Align::Center);
      c.text(Canvas::W / 2, 160, "step " + std::to_string(st + 1), col::DIM, Font::Small, Align::Center);
      return;
    } else if (sq) {
      c.text(Canvas::W - 10, 40, "SEQUENCER", col::ACCENT, Font::Small, Align::Right);
      c.text(Canvas::W / 2, 100, noteName(l.seqNote), l.seqGate ? col::ACCENT : col::TEXT, Font::Big, Align::Center);
      c.text(Canvas::W / 2, 160, "step " + std::to_string(l.seqStep + 1), col::DIM, Font::Small, Align::Center);
      return;
    }
    if (s.voct[o] == VoctFunc::Nothing) {
      c.text(Canvas::W / 2, 110, "nothing", col::DIM, Font::Big, Align::Center);
      return;
    }
    if (const int m = voctModule(s.voct[o]); m >= 0) {  // v3.38
      c.text(Canvas::W - 10, 40, OUT_MODE_NAMES[(int)s.module(m).mode], modeColour(s.module(m).mode), Font::Small, Align::Right);
      c.text(Canvas::W / 2, 110, volts(l.voctV[o]), col::TEXT, Font::Big, Align::Center);
      c.text(Canvas::W / 2, 160, "module " + std::to_string(m + 1), col::DIM, Font::Small, Align::Center);
      return;
    }
    if (s.voct[o] != VoctFunc::Drift) {
      const int v = std::max(0, voctVoice(s.voct[o]));
      c.text(Canvas::W - 10, 40, "MIDI voice " + std::to_string(v + 1), col::MIDI, Font::Small, Align::Right);
      c.text(Canvas::W / 2, 110, noteName(l.voiceNote[v]), l.voiceGate[v] ? col::MIDI : col::TEXT, Font::Big,
             Align::Center);
      return;
    }
    const UiLive::Drift &d = l.drift[o];
    bool holding = d.hold && !d.paused;
    bool quant = d.mode == 2 && !d.paused;
    // HOLD WAIT = the pitch is moving (played, retuned): hold waits until it sits still for 5 s.
    bool waiting = holding && d.signal && !d.settled;
    const char *st = d.noResponse ? "NO RESPONSE"
                     : d.paused   ? "TUNING"
                     : quant      ? "QUANTIZE"
                     : waiting    ? "HOLD WAIT"
                     : holding    ? "HOLD"
                                  : "FREE";
    c.text(Canvas::W - 10, 40, st,
           d.noResponse ? col::BAD : waiting ? col::WARN : (holding || quant) ? col::GOOD : col::WARN, Font::Small,
           Align::Right);
    if (!d.signal) {
      c.text(Canvas::W / 2, 110, "no signal", col::DIM, Font::Big, Align::Center);
      return;
    }
    int n = (int)std::lround(69.0 + 12.0 * std::log2(d.hz / 440.0));
    c.text(Canvas::W / 2, 100, noteName(n), col::TEXT, Font::Big, Align::Center);
    if (d.targetHz > 0) c.text(Canvas::W / 2, 160, fmt("%+.1f ct", d.errCents), col::DIM, Font::Small, Align::Center);
  }

  int mod_ = 0;  // the module being edited
  int sel_ = 0;
  std::string msg_;     // short message after a push (recentered / no signal)
  int edit_ = 0;        // picture editor: the part being changed (0 = not editing)
  OutCfg backup_{};     // the output as it was before the edit, for "back = cancel"
  int msgFrames_ = 0;
};

// ---------------------------------------------------------------- one CV output
// A menu page with a live "scope" of the output above the settings.
// "Module 1" .. "Module 16": the names of the cables' ends, without the word CV
static const std::vector<std::string> &moduleNames() {
  static const std::vector<std::string> v = [] {
    std::vector<std::string> n;
    for (int i = 1; i <= NUM_MODULES; i++) n.push_back("Module " + std::to_string(i));
    return n;
  }();
  return v;
}
class OutputPage : public MenuPage {
 public:
  // "CV 3" while jack 3 plays this module, else "Module 3": another jack may play it (v3.28.2)
  std::string title() const override {
    return (i_ < NUM_OUT && jackModule(jackMod_) == i_ ? "CV" : "Module ") + std::to_string(i_ + 1);
  }
  OutputPage(Ui &ui, int i) : MenuPage("CV" + std::to_string(i + 1)), i_(i), jackMod_(ui.settings().ports(i).jackMod) {
    Settings &s = ui.settings();
    OutCfg *o = &s.module(i);  // the lambdas below keep this pointer; the Settings live forever
    auto is = [o](std::initializer_list<OutMode> ms) {
      return [o, ms = std::vector<OutMode>(ms)]() {
        for (OutMode m : ms)
          if (o->mode == m) return true;
        return false;
      };
    };
    using S = Number::Scale;
    std::vector<std::string> modes = names(OUT_MODE_NAMES);
    modes.erase(modes.begin() + (int)OutMode::Lfo);  // the old free LFO (patch.h): line 1 is LfoGated, and so on
    add(std::make_unique<Choice>("Mode", modes, [o] { return std::max(0, (int)o->mode - 1); },
                                 [o, jk = &s.ports(i), i](int line) {
                                   const int v = line ? line + 1 : 0;
                                   // switched on here = you want it on this jack: plug it in again
                                   if (i < NUM_OUT && o->mode == OutMode::Off && v && jk->jackMod == JACK_NOTHING) jk->jackMod = (uint8_t)i;
                                   // a quantizer follows its input, until you choose a trigger
                                   if ((OutMode)v == OutMode::Quantizer && o->mode != OutMode::Quantizer) o->trigger = TRIG_NONE;
                                   if ((OutMode)v == OutMode::Wobble && o->mode != OutMode::Wobble) {
                                     o->depth = WOBBLE_DEPTH, o->rate = WOBBLE_RATE, o->offset = 0;
                                   }
                                   changeMode(*o, i, (OutMode)v);
                                 }));
    ExtraCfg *x = &s.extraOf(i);  // v3.38
    add(std::make_unique<Choice>("Colour", names(noise::TYPE_NAMES), [x] { return (int)x->noise; },
                                 [x](int v) { x->noise = (uint8_t)v; }))->showIf(is({OutMode::Noise}));
    auto wob = is({OutMode::Wobble});  // v3.40
    add(std::make_unique<Choice>("Type", names(wobble::TYPE_NAMES), [x] { return (int)x->wobble; },
                                 [x](int v) { x->wobble = (uint8_t)v; }))->showIf(wob);
    // In cents, because it is mostly for a pitch: 1200 cents = an octave = 1 V
    add(std::make_unique<Number>("Depth", [o] { return o->depth * 1200; }, [o](float v) { o->depth = v / 1200; }, 1, 6000,
                                 0.06f, S::Log, "ct", 0))->showIf(wob);
    add(std::make_unique<Number>("Speed", [o] { return o->rate; }, [o](float v) { o->rate = v; }, 0.01f, 50.0f, 0.06f,
                                 S::Log, "Hz", 2))->showIf(wob);
    std::vector<std::string> scales = {QSCALE_FIRST};
    for (const char *n : scale::SCALE_NAMES) scales.push_back(n);
    auto quant = is({OutMode::Quantizer});
    add(std::make_unique<Choice>("Scale", scales, [x] { return (int)x->qscale; }, [x](int v) { x->qscale = (uint8_t)v; }))
        ->showIf(quant);
    add(std::make_unique<Choice>("Key", names(scale::KEY_NAMES), [x] { return (int)x->qkey; },
                                 [x](int v) { x->qkey = (uint8_t)v; }))->showIf([quant, x] { return quant() && x->qscale; });
    // v3.36.1 a logic module: its type and its two inputs right at the top
    RhythmCfg *r = &s.rhythmOf(i);
    auto logicOp = [o, r](std::initializer_list<rhythm::Op> without) {  // shown for every type except these
      return [o, r, w = std::vector<rhythm::Op>(without)] {
        return o->mode == OutMode::Logic && std::find(w.begin(), w.end(), (rhythm::Op)r->op) == w.end();
      };
    };
    add(std::make_unique<Choice>("Logic", names(rhythm::OP_NAMES), [r] { return (int)r->op; },
                                 [r](int v) { r->op = (uint8_t)v; }))->showIf(is({OutMode::Logic}));
    add(std::make_unique<Choice>("Input A", names(TRIG_NAMES), [o] { return (int)o->trigger; },
                                 [o](int v) { o->trigger = (uint8_t)v; }))->showIf(logicOp({rhythm::Op::Compare}));
    add(std::make_unique<Choice>("Input B", names(TRIG_NAMES), [r] { return (int)r->inB; },
                                 [r](int v) { r->inB = (uint8_t)v; }))
        ->showIf(logicOp({rhythm::Op::NotA, rhythm::Op::Toggle, rhythm::Op::Bernoulli, rhythm::Op::BernoulliInv,
                          rhythm::Op::Compare}));
    // The gate that starts it: GATE n by default (the jack above), or a MIDI voice.
    add(std::make_unique<Choice>("Gate", names(TRIG_NAMES), [o] { return (int)o->trigger; },
                                 [o](int v) { o->trigger = (uint8_t)v; }))
        ->showIf([o] { return usesTrigger(o->mode) && o->mode != OutMode::MidiPitch && o->mode != OutMode::Logic; });
    add(std::make_unique<Choice>("MIDI voice", std::vector<std::string>{"1", "2", "3", "4"},
                                 [o] { return std::max(0, voiceOfTrig(o->trigger)); },
                                 [o](int v) { o->trigger = trigOfVoice(v); }))->showIf(is({OutMode::MidiPitch}));
    UiHost *h = &ui.host();
    add(std::make_unique<Choice>("Mute", std::vector<std::string>{"Off", "On (0 V)"},
                                 [h, i] { return h->muted(i) ? 1 : 0; },
                                 [h, i](int v) { if (h->muted(i) != (v == 1)) h->toggleMute(i); }));
    auto lfo = is({OutMode::Lfo, OutMode::LfoGated});
    add(std::make_unique<Choice>("Shape", names(SHAPE_NAMES), [o] { return (int)o->shape; },
                                 [o](int v) { o->shape = (uint8_t)v; }))->showIf(lfo);
    // Synced: one LFO cycle per note length of the master clock, instead of a rate in Hz.
    add(std::make_unique<Choice>("Sync to clock", std::vector<std::string>{"Off", "On"}, [o] { return (int)o->sync; },
                                 [o](int v) { o->sync = (uint8_t)v; }))->showIf(lfo);
    add(std::make_unique<Number>("Rate", [o] { return o->rate; }, [o](float v) { o->rate = v; }, 0.01f, 50.0f, 0.06f,
                                 S::Log, "Hz", 2))->showIf([lfo, o] { return lfo() && !o->sync; });
    // Note length: the clock output's speed, a synced LFO's cycle, or the Clock trigger.
    add(std::make_unique<Choice>("Note length", names(DIV_NAMES), [o] { return (int)o->div; },
                                 [o](int v) { o->div = (uint8_t)v; }))->showIf([o] { return usesDiv(*o); });
    // Depth and offset: the LFO's swing, or the range of a sample & hold (offset +- depth)
    auto swing = is({OutMode::Lfo, OutMode::LfoGated, OutMode::SampleHold, OutMode::Noise});
    add(std::make_unique<Number>("Depth (peak)", [o] { return o->depth; }, [o](float v) { o->depth = v; }, 0.0f, 5.0f,
                                 0.1f, S::Linear, "V", 1))->showIf(swing);
    add(std::make_unique<Number>("Offset", [o] { return o->offset; }, [o](float v) { o->offset = v; }, -5.0f, 5.0f,
                                 0.1f, S::Linear, "V", 1))->showIf(swing);
    auto env = is({OutMode::Envelope});
    add(std::make_unique<Number>("Attack", [o] { return o->attack * 1000; }, [o](float v) { o->attack = v / 1000; },
                                 1.0f, 10000.0f, 0.12f, S::Log, "ms", 0))->showIf(env);  // stored in s, shown in ms
    add(std::make_unique<Number>("Decay", [o] { return o->decay * 1000; }, [o](float v) { o->decay = v / 1000; },
                                 1.0f, 10000.0f, 0.12f, S::Log, "ms", 0))->showIf(env);  // stored in s, shown in ms
    add(std::make_unique<Number>("Sustain", [o] { return o->sustain * 100; }, [o](float v) { o->sustain = v / 100; },
                                 0.0f, 100.0f, 2.0f, S::Linear, "%", 0))->showIf(env);
    add(std::make_unique<Number>("Release", [o] { return o->release * 1000; }, [o](float v) { o->release = v / 1000; },
                                 1.0f, 10000.0f, 0.12f, S::Log, "ms", 0))->showIf(env);
    add(std::make_unique<Number>("Peak", [o] { return o->peak; }, [o](float v) { o->peak = v; }, 0.0f, 10.0f, 0.1f,
                                 S::Linear, "V", 1))->showIf(env);
    add(std::make_unique<Number>("Voltage", [o] { return o->fixedV; }, [o](float v) { o->fixedV = v; }, outMin(i),
                                 outMax(i), 0.05f, S::Linear, "V", 2))->showIf(is({OutMode::Fixed}));
    // v3.19 rhythm and logic (rhythm.h)
    auto euc = is({OutMode::Euclid});
    auto drm = is({OutMode::Drums});
    auto rh = is({OutMode::Euclid, OutMode::Drums});
    add(std::make_unique<Number>("Steps", [r] { return (float)r->steps; }, [r](float v) { r->steps = (uint8_t)v; }, 1,
                                 32, 1, S::Linear, "", 0))->showIf(euc);
    add(std::make_unique<Number>("Hits", [r] { return (float)r->hits; }, [r](float v) { r->hits = (uint8_t)v; }, 0,
                                 32, 1, S::Linear, "", 0))->showIf(euc);
    add(std::make_unique<Number>("Rotate", [r] { return (float)r->rotate; }, [r](float v) { r->rotate = (uint8_t)v; },
                                 0, 31, 1, S::Linear, "", 0))->showIf(euc);
    add(std::make_unique<Choice>("Drum", names(rhythm::VOICE_NAMES), [r] { return (int)r->voice; },
                                 [r](int v) { r->voice = (uint8_t)v; }))->showIf(drm);
    add(std::make_unique<Number>("Map (style)", [r] { return r->map * 100; }, [r](float v) { r->map = v / 100; }, 0,
                                 100, 1, S::Linear, "%", 0))->showIf(drm);
    add(std::make_unique<Number>("Fill", [r] { return r->fill * 100; }, [r](float v) { r->fill = v / 100; }, 0, 100,
                                 1, S::Linear, "%", 0))->showIf(drm);
    add(std::make_unique<Number>("Ratchet", [r] { return (float)r->ratchet; },
                                 [r](float v) { r->ratchet = (uint8_t)v; }, 1, 4, 1, S::Linear, "x", 0))->showIf(rh);
    auto cmp = [o, r] { return o->mode == OutMode::Logic && r->op == (uint8_t)rhythm::Op::Compare; };
    add(std::make_unique<Choice>("Compare module", moduleNames(), [r] { return (int)(r->inB % NUM_MODULES); },
                                 [r](int v) { r->inB = (uint8_t)v; }))->showIf(cmp);
    add(std::make_unique<Number>("Above", [r] { return r->level; }, [r](float v) { r->level = v; }, -5, 10, 0.1f,
                                 S::Linear, "V", 1))->showIf(cmp);
    add(std::make_unique<Number>("Chance", [r] { return r->chance * 100; }, [r](float v) { r->chance = v / 100; }, 0,
                                 100, 1, S::Linear, "%", 0))
        ->showIf([o, r] {
          rhythm::Op op = (rhythm::Op)r->op;
          return o->mode == OutMode::Euclid || o->mode == OutMode::Drums ||
                 (o->mode == OutMode::Logic && (op == rhythm::Op::Bernoulli || op == rhythm::Op::BernoulliInv));
        });
    // v3.14 ports (all of them can also be patched on the web page's Patch cables tab)
    PortCfg *pc = &s.ports(i);
    ExtraCfg *zx = &s.extraOf(i);  // v3.42.1
    uint8_t *cu = &s.curveOf(i);  // v3.43
    add(std::make_unique<Choice>("Decay curve", std::vector<std::string>{"straight", "natural"}, [cu] { return (int)*cu; },
                                 [cu](int v) { *cu = (uint8_t)v; }))->showIf(env);
    add(std::make_unique<Choice>("New trigger", std::vector<std::string>{"goes on", "starts at 0"},
                                 [zx] { return (int)zx->fromZero; }, [zx](int v) { zx->fromZero = (uint8_t)v; }))->showIf(env);
    add(std::make_unique<Choice>("Cycle (loop)", std::vector<std::string>{"Off", "On"}, [pc] { return (int)pc->cycle; },
                                 [pc](int v) { pc->cycle = (uint8_t)v; }))->showIf(env);
    add(std::make_unique<Choice>("Retrigger", names(RETRIG_NAMES), [pc] { return (int)pc->retrig; },
                                 [pc](int v) { pc->retrig = (uint8_t)v; }))
        ->showIf(is({OutMode::Envelope, OutMode::Lfo, OutMode::LfoGated, OutMode::Euclid, OutMode::Drums}));
    add(std::make_unique<Number>("Level", [pc] { return pc->level * 100; }, [pc](float v) { pc->level = v / 100; },
                                 0.0f, 100.0f, 2.0f, S::Linear, "%", 0))->showIf([o] { return o->mode != OutMode::Off; });
    // v3.38 the one output of this module: which of its signals it gives
    add(std::make_unique<Choice>("Output gives", names(JACK_OUT_NAMES), [x] { return (int)x->output; },
                                 [x](int v) { x->output = (uint8_t)v; }))
        ->showIf([o] { return outputChoices(o->mode) == 0b1111; });
    add(std::make_unique<Choice>("Output gives", std::vector<std::string>{"Main", "Inverted"},
                                 [x] { return x->output == 1 ? 1 : 0; }, [x](int v) { x->output = (uint8_t)v; }))
        ->showIf([o] { return outputChoices(o->mode) == 0b0011; });
    if (i >= NUM_OUT) return;  // v3.60: modules 9..16 have no jack of their own
    // The jack plays a module, or a source without a module in between
    add(std::make_unique<Choice>("Jack plays a", names(JACK_KIND_NAMES), [x] { return (int)x->jackKind; },
                                 [x](int v) {
                                   x->jackKind = (uint8_t)v;
                                   x->jackSrc = (JackKind)v == JackKind::Value ? (uint8_t)ModSrc::CcOut1 : 0;
                                 }));
    auto kind = [x](JackKind k) { return [x, k] { return x->jackKind == (uint8_t)k; }; };
    auto src = [x] { return (int)x->jackSrc; };
    auto setSrc = [x](int v) { x->jackSrc = (uint8_t)v; };
    add(std::make_unique<Choice>("Source", names(TRIG_NAMES), src, setSrc))->showIf(kind(JackKind::Gate));
    add(std::make_unique<Choice>("Source", names(MOD_SRC_NAMES), src, setSrc))->showIf(kind(JackKind::Value));
    add(std::make_unique<Choice>("Source", std::vector<std::string>{"V/oct A", "V/oct B"}, src, setSrc))
        ->showIf(kind(JackKind::VoctCopy));
    add(std::make_unique<Choice>("Jack plays", names(MODULE_NAMES), [pc] { return (int)pc->jackMod; },
                                 [pc](int v) { pc->jackMod = (uint8_t)v; }))->showIf(kind(JackKind::Module));
    add(std::make_unique<Choice>("Jack output", names(JACK_OUT_NAMES), [pc] { return (int)pc->jackOut; },
                                 [pc](int v) { pc->jackOut = (uint8_t)v; }))->showIf(kind(JackKind::Module));
  }

 private:
  int i_;
  const uint8_t &jackMod_;  // which module jack i plays, live from the settings
};

// ---------------------------------------------------------------- MIDI
// v3.38 what the MIDI outputs with a choice give: CCs, single keys and program changes. They are
// patched on the web page, or chosen here as "CC out 1", "MIDI note 1" ... in a trigger or source list.
class MidiOutsPage : public MenuPage {
 public:
  explicit MidiOutsPage(Ui &ui) : MenuPage("MIDI outputs") {
    IoCfg *io = &ui.settings().io;
    auto number = [this](const std::string &name, uint8_t *v, int from) {
      add(std::make_unique<Number>(name, [v, from] { return (float)(*v + from); },
                                   [v, from](float x) { *v = (uint8_t)(x - from); }, from, 127 + from, 1,
                                   Number::Scale::Linear, "", 0));
    };
    for (int k = 0; k < NUM_CC_OUT; k++) number("CC out " + std::to_string(k + 1), &io->cc[k], 0);
    std::vector<std::string> keys;
    for (int n = 0; n < 128; n++) keys.push_back(noteName(n));
    for (int k = 0; k < NUM_NOTE_OUT; k++) {
      uint8_t *v = &io->note[k];
      add(std::make_unique<Choice>("MIDI note " + std::to_string(k + 1), keys, [v] { return (int)*v; },
                                   [v](int x) { *v = (uint8_t)x; }));
    }
    for (int k = 0; k < NUM_PC_OUT; k++) number("MIDI program " + std::to_string(k + 1), &io->pc[k], 1);
    add(std::make_unique<Choice>("Program loads patch", std::vector<std::string>{"No", "Yes"},
                                 [io] { return (int)io->pcLoad; }, [io](int v) { io->pcLoad = (uint8_t)v; }));
  }
};

class MidiPage : public MenuPage {
 public:
  MidiPage(Ui &ui, Page *outs) : MenuPage("MIDI") {
    Settings &s = ui.settings();
    MidiCfg *m = &s.midi;
    std::vector<std::string> chans = {"All"};
    for (int c = 1; c <= 16; c++) chans.push_back(std::to_string(c));
    using S = Number::Scale;
    add(std::make_unique<Choice>("Channel", chans, [m] { return (int)m->channel; }, [m](int v) { m->channel = v; }));
    add(std::make_unique<Choice>("Voices", std::vector<std::string>{"1 (mono)", "2 low / high", "2 in turn", "4 voices"},
                                 [m] { return m->voices - 1; }, [m](int v) { m->voices = v + 1; }));
    for (int o = 0; o < 2; o++) {
      VoctFunc *f = &s.voct[o];
      add(std::make_unique<Choice>(o == 0 ? "V/oct A (with L)" : "V/oct B (with R)", names(VOCT_FUNC_NAMES),
                                   [f] { return (int)*f; }, [f](int v) { *f = (VoctFunc)v; }));
    }
    // At -5..+5 V the two V/oct jacks have their own 0 V note (main menu). This one is then only for
    // a sequencer pitch on a CV jack.
    add(std::make_unique<Number>("0 V note CV jack", [m] { return (float)m->zeroNote; },
                                 [m](float v) { m->zeroNote = (uint8_t)v; }, 0, 96, 1, S::Linear, "", 0));
    add(std::make_unique<Number>("Bend range", [m] { return (float)m->bendRange; },
                                 [m](float v) { m->bendRange = (uint8_t)v; }, 0, 12, 1, S::Linear, "semi", 0));
    GlideCfg *g = &s.glide;  // v3.42
    add(std::make_unique<Number>("Glide", [g] { return g->ms; }, [g](float v) { g->ms = v; }, 0, 2000, 5,
                                 S::Linear, "ms", 0));
    add(std::make_unique<Choice>("Glide between", std::vector<std::string>{"tied notes", "all notes"},
                                 [g] { return (int)g->always; }, [g](int v) { g->always = (uint8_t)v; }))
        ->showIf([g] { return g->ms > 0; });
    add(std::make_unique<Choice>("Add drift corr.", std::vector<std::string>{"No", "Yes"},
                                 [m] { return (int)m->driftCorr; }, [m](int v) { m->driftCorr = v; }));
    add(std::make_unique<Link>("CC, notes, program", outs));
    ui_ = &ui;
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    // v3.35 four voices: only the notes, there is no room for their names
    for (int v = 0; v < 4 && l.voices > 2; v++) {
      c.text(6 + v * 58, y + 2, noteName(l.voiceNote[v]), l.voiceGate[v] ? col::TEXT : col::DIM);
      dot(c, 48 + v * 58, y + 10, l.voiceGate[v] ? 1 : 0, col::MIDI);
    }
    for (int v = 0; v < 2 && l.voices <= 2; v++) {
      int x = 6 + v * 110;
      bool active = v < l.voices;
      c.text(x, y + 2, "v" + std::to_string(v + 1), active ? col::DIM : col::LINE);
      c.text(x + 24, y + 2, active ? noteName(l.voiceNote[v]) : std::string("-"), active ? col::TEXT : col::LINE);
      dot(c, x + 70, y + 10, active ? (l.voiceGate[v] ? 1 : 0) : -1, col::MIDI);
    }
    c.text(Canvas::W - 6, y + 2, std::fabs(l.bend) > 0.01f ? fmt("bend %+.2f", l.bend) : "mod " + std::to_string(l.modWheel), col::DIM, Font::Small, Align::Right);
    // MIDI input check: does anything arrive at all, and on which channel?
    std::string in;
    uint16_t inCol = col::DIM;
    if (!l.midiBytes) {
      in = "IN: nothing yet";
      inCol = col::WARN;
    } else if (l.midiAgeMs < 1000) {
      in = l.midiLastCh ? "IN: ch " + std::to_string(l.midiLastCh) + " now" : "IN: clock now";
      inCol = col::GOOD;
    } else {
      in = "IN: " + std::to_string(l.midiAgeMs / 1000) + " s ago";
    }
    const int za = ui_->host().voctZeroNote(0), zb = ui_->host().voctZeroNote(1);
    c.text(6, y + 20, "0 V = " + noteName(za) + (za != zb ? " / " + noteName(zb) : ""), col::DIM);
    c.text(Canvas::W - 6, y + 20, in, inCol, Font::Small, Align::Right);
    c.hline(0, y + 39, Canvas::W, col::LINE);
    return 42;
  }

 private:
  Ui *ui_;
};

// ---------------------------------------------------------------- clock
class ClockPage : public MenuPage {
 public:
  explicit ClockPage(Ui &ui) : MenuPage("Clock") {
    ClockCfg *k = &ui.settings().clock;
    add(std::make_unique<Choice>("Source", names(CLOCK_SRC_NAMES), [k] { return (int)k->source; },
                                 [k](int v) { k->source = (ClockSrc)v; }));
    add(std::make_unique<Number>("Tempo", [k] { return k->bpm; }, [k](float v) { k->bpm = v; }, 20, 300, 1,
                                 Number::Scale::Linear, "BPM", 0));
    BarCfg *b = &ui.settings().bar;  // v3.26
    add(std::make_unique<Number>("Beats per bar", [b] { return (float)b->beats; }, [b](float v) { b->beats = (uint8_t)v; },
                                 1, 16, 1, Number::Scale::Linear, "", 0));
    // v3.16: the gate inputs as clock, reset and run (a gate can still trigger modules too)
    GateInCfg *g = &ui.settings().gatein;
    add(std::make_unique<Choice>("Clock in", names(GATE_SEL_NAMES), [g] { return (int)g->clock; },
                                 [g](int v) { g->clock = (uint8_t)v; }));
    add(std::make_unique<Choice>("One pulse is", names(DIV_NAMES), [g] { return (int)g->div; },
                                 [g](int v) { g->div = (uint8_t)v; }))->showIf([g] { return g->clock != 0; });
    add(std::make_unique<Choice>("Reset in", names(GATE_SEL_NAMES), [g] { return (int)g->reset; },
                                 [g](int v) { g->reset = (uint8_t)v; }));
    add(std::make_unique<Choice>("Run in", names(GATE_SEL_NAMES), [g] { return (int)g->run; },
                                 [g](int v) { g->run = (uint8_t)v; }));
    for (int k = 0; k < NUM_CLK_OUT; k++) {  // v3.38
      uint8_t *v = &ui.settings().io.clk[k];
      add(std::make_unique<Choice>("Clock out " + std::to_string(k + 1), names(DIV_NAMES), [v] { return (int)*v; },
                                   [v](int x) { *v = (uint8_t)x; }));
    }
    // The level where the "Audio in L / R" triggers switch on
    add(std::make_unique<Number>("Audio trig level", [g] { return g->audioThr; }, [g](float v) { g->audioThr = v; },
                                 0.05f, 10.0f, 0.05f, Number::Scale::Linear, "Vpp", 2));
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    // Big tempo, where it comes from, and a dot that blinks on every quarter note.
    c.text(10, y + 6, fmt("%.1f", l.bpm), col::TEXT, Font::Big);
    c.text(Canvas::W - 30, y + 18, !l.clockRunning ? "stopped" : l.clockExt ? "external" : "internal",
           l.clockExt ? col::MIDI : col::DIM, Font::Small, Align::Right);
    c.fillCircle(Canvas::W - 14, y + 26, 6, l.beat ? col::ACCENT : col::LINE);
    c.hline(0, y + 52, Canvas::W, col::LINE);
    return 55;
  }
};

// ---------------------------------------------------------------- key and scale (v3.13)
// One key + scale for the whole module: the pitch quantizer (Pitch hold / quantize, mode
// Quantize) pulls the VCO to the nearest note of it, and MIDI and sequencer notes can be
// moved to it before they reach the V/oct jacks.
class ScalePage : public MenuPage {
 public:
  explicit ScalePage(Ui &ui) : MenuPage("Key / scale") {
    ScaleCfg *k = &ui.settings().scale;
    cfg_ = k;
    add(std::make_unique<Choice>("Key", names(scale::KEY_NAMES), [k] { return (int)k->key; },
                                 [k](int v) { k->key = (uint8_t)v; }));
    add(std::make_unique<Choice>("Scale", names(scale::SCALE_NAMES), [k] { return (int)k->type; },
                                 [k](int v) { k->type = (uint8_t)v; }));
    add(std::make_unique<Choice>("MIDI notes", std::vector<std::string>{"as played", "in key"},
                                 [k] { return (int)k->snapMidi; }, [k](int v) { k->snapMidi = (uint8_t)v; }));
    add(std::make_unique<Choice>("Sequencer", std::vector<std::string>{"as written", "in key"},
                                 [k] { return (int)k->snapSeq; }, [k](int v) { k->snapSeq = (uint8_t)v; }));
  }

 protected:
  int header(Canvas &c, const UiLive &, int y) override {
    // The 12 notes of the octave, the ones in the scale lit, the root in the accent colour.
    const ScaleCfg &k = *cfg_;
    int w = (Canvas::W - 20) / 12;
    for (int n = 0; n < 12; n++) {
      int note = (k.key + n) % 12;
      bool in = scale::inScale(note, k.key, k.type), root = n == 0;
      uint16_t bg = root ? col::ACCENT : in ? col::TEXT : col::LINE;
      c.fillRect(10 + n * w, y + 6, w - 2, 22, bg);
      c.text(10 + n * w + (w - 2) / 2, y + 34, scale::KEY_NAMES[note], in ? col::TEXT : col::DIM, Font::Small,
             Align::Center);
    }
    c.hline(0, y + 52, Canvas::W, col::LINE);
    return 55;
  }

 private:
  const ScaleCfg *cfg_ = nullptr;  // the live settings, so the picture follows every turn
};

// ---------------------------------------------------------------- sequencer
// The note list for a step: "rest", then C1 .. C7.
static constexpr int SEQ_LOW = 24, SEQ_HIGH = 96;
static std::vector<std::string> seqNoteNames() {
  std::vector<std::string> v = {"rest"};
  for (int n = SEQ_LOW; n <= SEQ_HIGH; n++) v.push_back(noteName(n));
  return v;
}

// One box per step: filled = a note, empty = rest, accent colour = playing now. Returns its height.
static int drawSteps(Canvas &c, Settings &s, int seq, const UiLive &l, int now, int y) {
  // the bank that plays, or the chosen one while it stands still
  const int b = now >= 0 ? l.seqBank[seq] : s.seqBank[seq].bank;
  const int n = bankSteps(s, seq, b), w = (Canvas::W - 12) / std::max(SEQ_MAX, n);
  for (int i = 0; i < n; i++) {
    const int x = 6 + i * w;
    const bool on = stepNote(s, seq, b, i) != 0;
    const uint16_t cc = i == now ? col::ACCENT : on ? col::DIM : col::LINE;
    if (w < 8) c.fillRect(x + 1, on || i == now ? y + 4 : y + 16, w - 1, on || i == now ? 14 : 2, cc);  // a long bank
    else if (on || i == now) c.fillRect(x + 1, y + 4, w - 3, 14, cc);
    else c.rect(x + 1, y + 4, w - 3, 14, cc);
  }
  c.text(6, y + 21, "bank " + std::to_string(b + 1), col::DIM, Font::Small);
  c.hline(0, y + 38, Canvas::W, col::LINE);
  return 41;
}

// Bank, length, speed, gate and the 16 notes: the same items for both sequencers.
// The length and the notes are those of the chosen bank (v3.28).
static void addSteps(MenuPage &p, Settings *s, int n) {
  SeqCfg *q = &seqOf(*s, n);
  SeqBankCfg *b = &s->seqBank[n];
  p.add(std::make_unique<Number>("Bank", [b] { return b->bank + 1.0f; }, [b](float v) { b->bank = (uint8_t)(v - 1); }, 1,
                               SEQ_BANKS, 1, Number::Scale::Linear, "", 0));
  auto trig = [&](const char *name, uint8_t *v) {
    p.add(std::make_unique<Choice>(name, names(TRIG_NAMES), [v] { return (int)*v; }, [v](int x) { *v = (uint8_t)x; }));
  };
  trig("Next bank in", &b->next);
  trig("Prev. bank in", &b->prev);
  p.add(std::make_unique<Number>("Steps", [s, n, b] { return (float)bankSteps(*s, n, b->bank); },
                               [s, n, b](float v) { bankSteps(*s, n, b->bank) = (uint8_t)v; }, 1, SEQ_LONG, 1,
                               Number::Scale::Linear, "", 0));
  p.add(std::make_unique<Choice>("Step length", names(DIV_NAMES), [q] { return (int)q->div; },
                               [q](int v) { q->div = (uint8_t)v; }));
  p.add(std::make_unique<Number>("Gate length", [q] { return (float)q->gateLen; },
                               [q](float v) { q->gateLen = (uint8_t)v; }, 5, 100, 5, Number::Scale::Linear, "%", 0));
  std::vector<std::string> notes = seqNoteNames();
  for (int i = 0; i < SEQ_MAX; i++) {
    p.add(std::make_unique<Choice>("Step " + std::to_string(i + 1), notes,
                                 [s, n, b, i] {
                                   const int x = bankNotes(*s, n, b->bank)[i];
                                   return x ? x - SEQ_LOW + 1 : 0;
                                 },
                                 [s, n, b, i](int v) { bankNotes(*s, n, b->bank)[i] = v ? (uint8_t)(v - 1 + SEQ_LOW) : 0; }))
        ->showIf([s, n, b, i] { return i < bankSteps(*s, n, b->bank); });
  }
}

// v3.26 the inputs of a sequencer: any trigger source, None = open
static void addSeqPorts(MenuPage &m, SeqPortCfg *p) {
  auto trig = [&](const char *name, uint8_t *v) {
    m.add(std::make_unique<Choice>(name, names(TRIG_NAMES), [v] { return (int)*v; }, [v](int x) { *v = (uint8_t)x; }));
  };
  trig("Run in", &p->run);
  m.add(std::make_unique<Choice>("Start plays", names(SEQ_START_NAMES), [p] { return (int)p->cont; },
                                 [p](int v) { p->cont = (uint8_t)v; }))->showIf([p] { return p->run != TRIG_NONE; });
  trig("Reverse in", &p->dir);
  trig("Reset in", &p->reset);
}

// v3.29: start / stop everything that follows the clock. On top of the menu and of each sequencer.
class RunItem : public Item {
 public:
  explicit RunItem(Ui &ui) : Item(""), ui_(ui) {}
  std::string label() const override { return ui_.host().seqRunning() ? "Stop sequencers" : "Start sequencers"; }
  std::string value() const override {  // a Run input on a gate decides by itself
    const uint8_t g = ui_.settings().gatein.run;
    return g ? "by GATE " + std::to_string(g) : ui_.host().seqRunning() ? "running" : "stopped";
  }
  void press(Ui &ui) override { ui.host().seqRun(!ui.host().seqRunning()); }

 private:
  Ui &ui_;
};

class SeqPage : public MenuPage {
 public:
  explicit SeqPage(Ui &ui) : MenuPage("Sequencer 1") {
    add(std::make_unique<RunItem>(ui));
    // What the V/oct jacks do, here too: otherwise the only way back to Drift hold
    // (or to the sequencer) is through the MIDI page.
    for (int o = 0; o < 2; o++) {
      VoctFunc *f = &ui.settings().voct[o];
      add(std::make_unique<Choice>(o == 0 ? "V/oct A (with L)" : "V/oct B (with R)", names(VOCT_FUNC_NAMES),
                                   [f] { return (int)*f; }, [f](int v) { *f = (VoctFunc)v; }));
    }
    SeqCfg *q = &ui.settings().seq;
    set_ = &ui.settings();
    add(std::make_unique<Choice>("Plays", names(SEQ_SOURCE_NAMES), [q] { return (int)q->source; },
                                 [q](int v) { q->source = (uint8_t)v; }));  // Song = imported on the web page
    // Live: these change the sequence while it runs
    PlayCfg *pl = &ui.settings().play;
    add(std::make_unique<Number>("Transpose", [pl] { return (float)pl->transpose; },
                                 [pl](float v) { pl->transpose = (int8_t)v; }, -24, 24, 1, Number::Scale::Linear, "st", 0));
    add(std::make_unique<Choice>("Direction", names(SEQ_DIR_NAMES), [pl] { return (int)pl->direction; },
                                 [pl](int v) { pl->direction = (uint8_t)v; }));
    add(std::make_unique<Choice>("MIDI key transp.", std::vector<std::string>{"Off", "On (C4 = 0)"},
                                 [pl] { return (int)pl->keyTranspose; }, [pl](int v) { pl->keyTranspose = (uint8_t)v; }));
    addSeqPorts(*this, &ui.settings().seqPort[0]);
    addSteps(*this, set_, 0);
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    return drawSteps(c, *set_, 0, l, l.seqStep, y);
  }

 private:
  Settings *set_;
};

// v3.44 record what you play on the MIDI keyboard into a bank (noterec.h). Menu > Sequencers >
// Record MIDI (until v3.65 also Back on the home screen). The recording goes on when you leave the page.
class RecordPage : public MenuPage {
 public:
  explicit RecordPage(Ui &ui) : MenuPage("Record"), s_(&ui.settings()) {
    add(std::make_unique<Action>("Record / stop", [this](Ui &u) { u.host().noteRecord(q_); }));
    add(std::make_unique<Choice>("Sequencer", std::vector<std::string>{"1", "2"}, [this] { return q_; },
                                 [this](int v) { q_ = v; }));
    add(std::make_unique<Number>("Bank", [this] { return s_->seqBank[q_].bank + 1.0f; },
                                 [this](float v) { s_->seqBank[q_].bank = (uint8_t)(v - 1); }, 1, SEQ_BANKS, 1,
                                 Number::Scale::Linear, "", 0));
    add(std::make_unique<Number>("Bars", [this] { return (float)bars(); },
                                 [this](float v) { s_->seqMore[q_].recBars = (uint8_t)std::min((int)v, most()); }, 1, 16, 1,
                                 Number::Scale::Linear, "", 0));
    add(std::make_unique<Number>("Beats per bar", [this] { return (float)s_->bar.beats; },
                                 [this](float v) { s_->bar.beats = (uint8_t)v; }, 1, 16, 1, Number::Scale::Linear, "", 0));
    std::vector<std::string> grid;
    for (uint8_t d : GRID) grid.push_back(DIV_NAMES[d]);
    add(std::make_unique<Choice>("Quantize", grid,
                                 [this] {
                                   for (int k = 0; k < (int)sizeof(GRID); k++)
                                     if (GRID[k] == s_->seqMore[q_].recDiv) return k;
                                   return 3;
                                 },
                                 [this](int v) { s_->seqMore[q_].recDiv = GRID[v]; }));
    add(std::make_unique<Number>("Tempo", [this] { return s_->clock.bpm; }, [this](float v) { s_->clock.bpm = v; }, 20, 300,
                                 1, Number::Scale::Linear, "BPM", 0));
    add(std::make_unique<Choice>("Click", names(CLICK_NAMES), [this] { return (int)s_->seqMore[0].click; },
                                 [this](int v) { s_->seqMore[0].click = (uint8_t)v; }));
    add(std::make_unique<Choice>("Plays", std::vector<std::string>{"its own jacks", "the MIDI voices"},
                                 [this] { return (int)s_->seqMore[q_].toMidi; },
                                 [this](int v) { s_->seqMore[q_].toMidi = (uint8_t)v; }));
    add(std::make_unique<Choice>("MIDI key transp.", std::vector<std::string>{"Off", "On (C4 = 0)"},
                                 [this] { return (int)s_->play.keyTranspose; },
                                 [this](int v) { s_->play.keyTranspose = (uint8_t)v; }));
    add(std::make_unique<RunItem>(ui));
    add(std::make_unique<Action>("Clear this bank", [this](Ui &u) {
      clearBank(*s_, q_, s_->seqBank[q_].bank);
      u.changed();
    }));
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override { return drawSteps(c, *s_, q_, l, q_ ? l.seqStep2 : l.seqStep, y); }

 public:
  // v3.45 while it records the whole screen is for the beats: a dot per beat of the bar, the one that
  // plays now is bright and jumps up. The encoder then only stops the recording.
  void draw(Canvas &c, const UiLive &l, Ui &ui) override {
    busy_ = l.noteRec && l.noteSeq == q_;
    if (!busy_) return MenuPage::draw(c, l, ui);
    c.clear(col::BG);
    Ui::titleBar(c, title(), l);
    const bool rec = l.noteRec == 3;
    const uint16_t now = rec ? col::BAD : col::ACCENT;
    const std::string what = l.noteRec == 1 ? "starts in " + std::to_string(l.noteBeat)
                             : rec          ? "bar " + std::to_string(l.noteBar) + " of " + std::to_string(l.noteBars)
                                            : "get ready";
    c.text(Canvas::W / 2, 40, what, l.noteRec == 1 ? col::DIM : now, Font::Big, Align::Center);
    const int n = std::max<int>(1, s_->bar.beats), row = n > 8 ? (n + 1) / 2 : n;  // more than 8 beats: two rows
    const int w = Canvas::W / row, big = std::min(w / 2 - 2, n > 8 ? 18 : 30);
    for (int i = 0; i < n; i++) {
      const bool on = l.noteRec > 1 && i + 1 == l.noteBeat;
      const int x = (i % row) * w + (Canvas::W - row * w) / 2 + w / 2, y = n > 8 ? (i < row ? 110 : 152) : 130;
      c.fillCircle(x, y, on && l.noteTick < 8 ? big : on ? big * 4 / 5 : big / 2, on ? now : col::LINE);
    }
    for (int i = 0; i < l.noteBars; i++) {  // the bars, filled when they are done
      const int bw = (Canvas::W - 20) / l.noteBars;
      c.fillRect(10 + i * bw, 188, bw - 3, 8, rec && i < l.noteBar - 1 ? col::DIM : rec && i == l.noteBar - 1 ? now : col::LINE);
    }
    c.text(Canvas::W / 2, 212, rec ? "push = stop" : "push = cancel", col::DIM, Font::Small, Align::Center);
  }
  void turn(int d, Ui &ui) override {
    if (!busy_) MenuPage::turn(d, ui);
  }
  void press(Ui &ui) override {
    if (busy_) ui.host().noteRecord(q_);
    else MenuPage::press(ui);
  }
  bool keepAwake() const override { return busy_; }

 private:
  static constexpr uint8_t GRID[] = {8, 11, 13, 14, 15, 16};  // DIV_NAMES: 1/4 1/8 1/8T 1/16 1/16T 1/32
  int most() const { return recBarsMax(std::max<int>(1, s_->bar.beats), s_->seqMore[q_].recDiv); }  // 64 steps at most
  int bars() const { return std::min<int>(s_->seqMore[q_].recBars, most()); }
  Settings *s_;
  int q_ = 0;  // the sequencer it records into
  bool busy_ = false;
};
constexpr uint8_t RecordPage::GRID[];

// v3.22 sequencer 2: plays voice 2 (trigger "Sequencer 2", V/oct B) while it is on
class Seq2Page : public MenuPage {
 public:
  explicit Seq2Page(Ui &ui) : MenuPage("Sequencer 2") {
    add(std::make_unique<RunItem>(ui));
    Seq2Cfg *t = &ui.settings().seq2;
    set_ = &ui.settings();
    add(std::make_unique<Choice>("Sequencer 2", std::vector<std::string>{"Off", "On"}, [t] { return (int)t->on; },
                                 [t](int v) { t->on = (uint8_t)v; }));
    add(std::make_unique<Number>("Transpose", [t] { return (float)t->transpose; },
                                 [t](float v) { t->transpose = (int8_t)v; }, -24, 24, 1, Number::Scale::Linear, "st", 0));
    add(std::make_unique<Choice>("Direction", names(SEQ_DIR_NAMES), [t] { return (int)t->direction; },
                                 [t](int v) { t->direction = (uint8_t)v; }));
    addSeqPorts(*this, &ui.settings().seqPort[1]);
    addSteps(*this, set_, 1);
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override { return drawSteps(c, *set_, 1, l, l.seqStep2, y); }

 private:
  Settings *set_;
};

// v3.25 the drum sequencer (drumseq.h): the grid at the top, and recording. The steps are
// on the drum grid (DrumGridPage) and on the web page.
class DrumPage : public MenuPage {
 public:
  using Make = std::function<Page *(std::unique_ptr<Page>)>;  // gives a page to the Ui, which keeps it
  DrumPage(Ui &ui, const Make &make) : MenuPage("Drum sequencer") {
    Settings *s = &ui.settings();
    DrumSeqCfg *d = &s->drum;
    DrumBankCfg *b = &s->bank;
    set_ = s;
    auto num = [](uint8_t *v) { return [v] { return (float)*v; }; };
    auto setNum = [](uint8_t *v) { return [v](float x) { *v = (uint8_t)x; }; };
    add(std::make_unique<RunItem>(ui));
    add(std::make_unique<Action>("Record / stop", [](Ui &u) { u.host().drumRecord(); }));
    add(std::make_unique<Choice>("Drum sequencer", std::vector<std::string>{"Off", "On"}, [d] { return (int)d->on; },
                                 [d](int v) { d->on = (uint8_t)v; }));
    add(std::make_unique<Number>("Pattern", [b] { return b->pattern + 1.0f; },
                                 [b](float v) { b->pattern = (uint8_t)(v - 1); }, 1, DRUM_PATTERNS, 1,
                                 Number::Scale::Linear, "", 0));
    add(std::make_unique<Number>("Record beats", num(&d->recBeats), setNum(&d->recBeats), 0, 64, 4,
                                 Number::Scale::Linear, "", 0));
    add(std::make_unique<Action>("  0 = until you stop it", [](Ui &) {}));
    add(std::make_unique<Choice>("Recording", std::vector<std::string>{"adds", "starts new"},
                                 [d] { return (int)d->recNew; }, [d](int v) { d->recNew = (uint8_t)v; }));
    add(std::make_unique<Number>("Steps", [s, b] { return (float)patSteps(*s, b->pattern); },
                                 [s, b](float v) { patSteps(*s, b->pattern) = (uint8_t)v; }, 1, DRUM_STEPS, 1, Number::Scale::Linear, "", 0));
    add(std::make_unique<Choice>("Step length", names(DIV_NAMES), [d] { return (int)d->div; },
                                 [d](int v) { d->div = (uint8_t)v; }));
    add(std::make_unique<Action>("Clear the pattern", [s, b](Ui &u) {
      for (auto &lane : patHits(*s, b->pattern))
        for (auto &x : lane) x = 0;
      u.changed();
    }));
    // v3.65 where the drums go: a CV jack as a gate. Modules can listen to them too ("Drum seq 1" ...)
    auto outs = std::make_unique<MenuPage>("Drum outputs"), ins = std::make_unique<MenuPage>("Drum inputs");
    std::vector<std::string> jacks = {"None"};
    for (int j = 1; j <= NUM_OUT; j++) jacks.push_back("CV " + std::to_string(j));
    for (int k = 0; k < NUM_PADS; k++)
      outs->add(std::make_unique<Choice>("Drum " + std::to_string(k + 1), jacks, [s, k] { return drumJack(*s, k) + 1; },
                                         [s, k](int v) { setDrumJack(*s, k, v - 1); }));
    auto trig = [&](const std::string &name, uint8_t *v) {  // v3.26 the inputs
      ins->add(std::make_unique<Choice>(name, names(TRIG_NAMES), [v] { return (int)*v; }, [v](int x) { *v = (uint8_t)x; }));
    };
    trig("Next pattern in", &b->next);
    trig("Prev. pattern in", &b->prev);
    for (int k = 0; k < NUM_PADS; k++) trig("Record " + std::to_string(k + 1) + " from", &s->pads[k].trigger);
    ins->add(std::make_unique<Choice>("Mute inputs", names(MUTE_MODE_NAMES), [b] { return (int)b->muteMode; },
                                      [b](int v) { b->muteMode = (uint8_t)v; }));
    for (int k = 0; k < NUM_PADS; k++) trig("Mute " + std::to_string(k + 1) + " in", &b->mute[k]);
    add(std::make_unique<Link>("Outputs", make(std::move(outs))));
    add(std::make_unique<Link>("Inputs", make(std::move(ins))));
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    // the pattern that plays, or the chosen one while it stands still
    const int p = l.drumStep >= 0 ? l.drumPat : set_->bank.pattern;
    const auto &hit = patHits(*set_, p);
    const int len = patSteps(*set_, p), n = len < 1 ? 1 : len, w = (Canvas::W - 12) / n;
    for (int s = 0; s < n; s++) {
      if (s == l.drumStep) c.fillRect(6 + s * w, y + 2, w - 1, 40, col::LINE);
      for (int k = 0; k < NUM_PADS; k++) {
        const bool on = hit[k][s >> 3] >> (s & 7) & 1;
        if (on) c.fillRect(6 + s * w, y + 3 + k * 5, w > 2 ? w - 1 : 1, 4, s == l.drumStep ? col::ACCENT : col::TEXT);
        else if (s % 4 == 0) c.fillRect(6 + s * w, y + 5 + k * 5, 1, 1, col::DIM);
      }
    }
    c.text(6, y + 45, "pattern " + std::to_string(p + 1), col::DIM, Font::Small);
    if (l.rec || l.noteRec) c.text(Canvas::W / 2, y + 45, recText(l), col::BAD, Font::Small, Align::Center);
    c.hline(0, y + 62, Canvas::W, col::LINE);
    return 65;
  }

 private:
  Settings *set_;
};

// v3.47.2: there is no pitch to show: is nothing plugged in, or is there a wave that is too low to
// measure? (In 0.25 s you need a few whole waves, so below about 16 Hz it doesn't work.)
static const char *whyNoPitch(const UiLive::Input &in) {
  return in.vpp > 0.05f ? "too low to measure: turn it up" : "no signal on the input";
}

// ---------------------------------------------------------------- VCO calibration
// Measures how one oscillator tracks 1 V/oct and says which trimmer to turn (maths and
// diagnosis in vcocal.h). While this page is open:
//   - the pitch loop of that input is paused and the V/oct jack is driven by this page only
//     (no hold correction, no quantizer: correction = 0)
//   - all CV outputs are held at 0 V (if "Mute CV outs" = Yes), so an LFO patched to FM
//     can't spoil the measurement
// Patch: oscillator audio -> IN L (or R), its V/oct from the jack paired with that input.
// Two measurements:
//   Scale          - steps the V/oct 0, 1, 2 ... octaves up and grades every octave
//   Octave switch  - holds the V/oct still; flip the VCO's octave switch and it measures
//                    each jump (should be a whole number of octaves): that's the OCTAVE trimmer
class CalPage : public MenuPage {
 public:
  explicit CalPage(Ui &ui) : MenuPage("VCO calibration"), ui_(ui) {
    // v3.47.3, from Jokke's module: the notes below 0 V vary a bit more than 3 ct from reading to
    // reading. The middle one of 10 readings (Speed = slow) is still good then.
    cal_.config().jitterMax = 10;
    using S = Number::Scale;
    add(std::make_unique<Choice>("Input", std::vector<std::string>{"L", "R"}, [this] { return input_; },
                                 [this](int v) { switchInput(v); }));
    add(std::make_unique<Choice>("Measure", std::vector<std::string>{"Scale", "Octave switch"},
                                 [this] { return mode_; },
                                 [this](int v) {
                                   mode_ = v;
                                   restart();
                                 }));
    // Step 1: tune the oscillator to "Low note" at 0 V with its own knob. Step 2: measure.
    add(std::make_unique<Action>("Start measuring", [this](Ui &) { startMeasuring(); }, nullptr))
        ->showIf([this] { return mode_ == 0 && tuning_; });
    add(std::make_unique<Action>("Tune again", [this](Ui &) { restart(); }, nullptr))
        ->showIf([this] { return mode_ == 0 && !tuning_; });
    add(std::make_unique<Choice>("Run", std::vector<std::string>{"continuous", "one sweep"}, [this] { return single_; },
                                 [this](int v) { single_ = v; }))
        ->showIf([this] { return mode_ == 0; });
    add(std::make_unique<Action>("Measure again", [this](Ui &) { startMeasuring(); }, nullptr))
        ->showIf([this] { return mode_ == 0 && single_ && !tuning_; });
    add(std::make_unique<Number>("Octaves", [this] { return (float)span_; },
                                 [this](float v) {
                                   span_ = (int)v;
                                   if (!tuning_) startMeasuring();
                                 },
                                 2, 5, 1, S::Linear, "", 0))
        ->showIf([this] { return mode_ == 0; });
    // Settling after each step / readings (0.25 s each) per octave
    add(std::make_unique<Choice>("Speed", std::vector<std::string>{"fast", "normal", "slow"}, [this] { return speed_; },
                                 [this](int v) {
                                   speed_ = v;
                                   if (!tuning_) startMeasuring();
                                 }))
        ->showIf([this] { return mode_ == 0; });
    add(std::make_unique<Number>("Tolerance", [this] { return cal_.config().tol; },
                                 [this](float v) { cal_.config().tol = v; }, 0.5f, 10, 0.5f, S::Linear, "ct", 1));
    add(std::make_unique<Number>("Max jitter", [this] { return cal_.config().jitterMax; },
                                 [this](float v) { cal_.config().jitterMax = v; }, 0.5f, 20, 0.5f, S::Linear, "ct", 1));
    // The note at 0 V, the same setting as in the main menu (for labels and the TUNE offset only:
    // the tracking results don't depend on it).
    std::vector<std::string> notes;
    for (int n = 24; n <= 72; n++) notes.push_back(noteName(n));
    add(std::make_unique<Choice>("0 V note", notes, [this] { return ref_ - 24; }, [this](int v) {
      ref_ = 24 + v;
      if (ui_.host().bipolar()) ui_.host().setVoctZeroNote(input_, ref_);
      restart();
    }));
    add(std::make_unique<Choice>("SCALE CW makes", std::vector<std::string>{"wider", "narrower"},
                                 [this] { return ui_.settings().trimDir[input_] == 2 ? 1 : 0; },
                                 [this](int v) { ui_.settings().trimDir[input_] = (uint8_t)(v + 1); }));
    add(std::make_unique<Choice>("Mute CV outs", std::vector<std::string>{"No", "Yes"}, [this] { return (int)mute_; },
                                 [this](int v) {
                                   mute_ = v;
                                   ui_.host().calMute(mute_);
                                 }));
  }
  void enter(Ui &ui) override {
    MenuPage::enter(ui);
    takeJack();
    ui.host().tunerOpen(input_);  // pitch loop paused, correction off: this page owns the jack
    ui.host().calMute(mute_);
    loadRef();
    restart();
  }
  void leave(Ui &ui) override {
    ui.host().calMute(false);
    ui.host().trimVolts(input_, NAN);
    ui.host().tunerClose(input_, 0);
    giveJackBack();
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    if (l.bipolar != bipolar_) {  // SW3 setting changed: other voltages
      bipolar_ = l.bipolar;
      loadRef();
      restart();
    }
    if (l.drift[input_].external) {
      c.text(8, y + 10, "MIDI / sequencer plays this V/oct:", col::WARN);
      c.text(8, y + 28, "set it to Drift hold (MIDI page).", col::DIM);
      return 60;
    }
    if (mode_ == 0 && tuning_) return tuneView(c, l, y);
    return mode_ == 0 ? scaleView(c, l, y) : switchView(c, l, y);
  }

 private:
  // ---- step 1: tune to the low note at 0 V, so every octave after it is a sensible voltage.
  // With SW3 at 0..10 V, 0 V is the very end of the DAC. Then it is the octave above it, at 1 V.
  int tuneView(Canvas &c, const UiLive &l, int y) {
    if (waitSeq_ == 0) {
      ui_.host().trimVolts(input_, voctcode::tuneVolts(bipolar_));
      waitSeq_ = 1;
    }
    const UiLive::Input &in = l.in[input_];
    c.text(8, y + 2, "1. Tune the VCO to " + noteName(tuneNote()) + " with its knob", col::TEXT);
    c.text(8, y + 20, fmt("   V/oct out %.2f V, SW3 menu: ", voctcode::tuneVolts(bipolar_)) + (l.bipolar ? "-5..+5" : "0..10"), col::DIM);
    if (!in.valid) {
      c.text(8, y + 44, whyNoPitch(in), col::WARN);
    } else {
      double midi = 69 + 12 * std::log2(in.hz / 440.0);
      double off = (midi - tuneNote()) * 100;  // cents from the note to tune to
      int n = (int)std::lround(midi);
      uint16_t cc = std::fabs(off) < 5 ? col::GOOD : std::fabs(off) < 50 ? col::WARN : col::BAD;
      c.text(8, y + 40, noteName(n), col::TEXT, Font::Big);
      c.text(110, y + 48, fmt("%+.1f ct from ", off) + noteName(tuneNote()), cc);
      // Far below anything musical: the jack is probably at -5 V (SW3 and the menu disagree)
      // Near enough (within 50 ct) and steady for 1 s: start by itself. The sweep measures
      // octave WIDTHS, so the exact tuning doesn't matter; it only keeps the voltages sensible.
      if (in.seq != lastSeq_) {
        lastSeq_ = in.seq;
        near_ = std::fabs(off) < 50 ? near_ + 1 : 0;
        if (near_ >= 4) {
          startMeasuring();
          return 121;
        }
      }
      if (in.hz < 20) c.text(8, y + 80, "very low: check SW3 vs Pitch hold > SW3 range", col::BAD);
      else if (std::fabs(off) >= 600) c.text(8, y + 80, std::fabs(off) > 3000 ? "octaves off: check SW3 setting"
                                                                             : "turn the VCO's tune / octave", col::WARN);
    }
    c.text(8, y + 98, retune_.empty() ? std::string("starts by itself within 50 ct") : retune_,
           retune_.empty() ? col::DIM : col::WARN);
    c.hline(0, y + 118, Canvas::W, col::LINE);
    return 121;
  }

  // ---- scale measurement
  int scaleView(Canvas &c, const UiLive &l, int y) {
    step(l);
    const int rowH = 17;
    // One row per octave interval: "C2-C3   -2.1 ct  narrow"
    for (int k = 1; k <= cal_.span(); k++) {
      int ry = y + 2 + (k - 1) * rowH;
      std::string lbl = noteName(lowNote() + 12 * (k - 1)) + "-" + noteName(lowNote() + 12 * k);
      c.text(8, ry, lbl, k == pt_ && running_ ? col::ACCENT : col::DIM);
      if (cal_.sweeps() == 0 || cal_.state(k) != VcoCal::PointState::Ok || cal_.state(k - 1) != VcoCal::PointState::Ok) {
        c.text(120, ry, cal_.sweeps() ? cal_.pointProblem(cal_.state(k) != VcoCal::PointState::Ok ? k : k - 1) : "-",
               cal_.sweeps() ? col::WARN : col::LINE);
        continue;
      }
      double e = cal_.octErr(k);
      uint16_t cc = std::fabs(e) <= 1 ? col::GOOD : std::fabs(e) <= cal_.config().tol ? col::TEXT : col::WARN;
      c.text(170, ry, fmt("%+.1f ct", e), cc, Font::Small, Align::Right);
      const char *w = std::fabs(e) <= cal_.config().tol ? "ok" : e > 0 ? "wide" : "narrow";
      c.text(184, ry, w, cc);
      if (cal_.state(0) == VcoCal::PointState::Ok)  // counted from the lowest note
        c.text(Canvas::W - 6, ry, fmt("%+.0f", cal_.cumulative(k)), col::LINE, Font::Small, Align::Right);  // cumulative
    }
    int yy = y + 4 + cal_.span() * rowH;
    if (cal_.sweeps() == 0) {
      c.text(8, yy, l.in[input_].valid ? "measuring " + noteName(lowNote() + 12 * pt_) + " ..." : whyNoPitch(l.in[input_]),
             col::DIM);
      c.hline(0, yy + 38, Canvas::W, col::LINE);
      return yy + 41 - y;
    }
    // Main scale + verdict + what to do
    bool valid = cal_.badPoint() < 0;
    if (valid) {
      c.text(8, yy, fmt("MAIN SCALE %+.1f ct/oct", cal_.scale()), col::TEXT);
      if (cal_.span() > cal_.lowerTop()) c.text(Canvas::W - 6, yy, fmt("HF %+.1f", cal_.hf()), col::DIM, Font::Small, Align::Right);
    }
    VcoCal::Verdict v = cal_.verdict();
    uint16_t vc = v == VcoCal::Verdict::Ok ? col::GOOD : (v == VcoCal::Verdict::Invalid || v == VcoCal::Verdict::Unstable) ? col::BAD : col::WARN;
    c.text(8, yy + 18, advice(v), vc);
    c.hline(0, yy + 38, Canvas::W, col::LINE);
    return yy + 41 - y;
  }

  // "C2 (-2 V): unstable, 4.1 ct": which note went wrong, and how
  std::string problem(int k) const {
    std::string s = noteName(lowNote() + 12 * k) + fmt(" (%+.0f V): ", low() + k) + cal_.pointProblem(k);
    return cal_.state(k) == VcoCal::PointState::Unstable ? s + fmt(", %.1f ct", cal_.spread(k)) : s;
  }
  std::string advice(VcoCal::Verdict v) const {
    using V = VcoCal::Verdict;
    uint8_t dir = ui_.settings().trimDir[input_];
    auto turn = [dir](bool needWider) -> std::string {
      bool cw = (dir != 2) == needWider;  // CW widens and we need wider, or CW narrows and we need narrower
      return cw ? " CW" : " CCW";
    };
    switch (v) {
      case V::Invalid: return problem(cal_.badPoint());
      case V::Unstable: return "UNSTABLE: results flip, check FM/warm-up";
      case V::ScaleWide: return "SCALE TOO WIDE: turn SCALE" + turn(false);
      case V::ScaleNarrow: return "SCALE TOO NARROW: turn SCALE" + turn(true);
      case V::HfSharp: return "TOP SHARP: HF trim (R50)";
      case V::HfFlat: return "TOP FLAT: HF trim (R50)";
      case V::Nonlinear: return "NONLINEAR: narrow + wide octaves";
      case V::Ok: {
        // Tracking is fine: how far is the low point from its note? (TUNE)
        double off = 1200.0 * std::log2(cal_.hz(0) / (440.0 * std::pow(2.0, (lowNote() - 69) / 12.0)));
        off -= 1200.0 * std::round(off / 1200.0);
        if (std::fabs(off) > cal_.config().tol) return fmt("TRACKING OK, TUNE %+.0f ct", off);
        return "TRACKING OK";
      }
      default: return "";
    }
  }

  // The measuring loop, once per frame: set the voltage, wait `settle` readings, collect `avg`
  // readings, next octave. Always upwards; back at the bottom it waits 3x longer (big step).
  void step(const UiLive &l) {
    static const int SETTLE[3] = {2, 4, 8}, AVG[3] = {4, 6, 10};  // in 0.25 s readings
    const UiLive::Input &in = l.in[input_];
    if (!running_) return;
    if (waitSeq_ == 0) {
      setPoint(0, in.seq, SETTLE[speed_] * 3);
      return;
    }
    if (in.seq == lastSeq_) return;
    lastSeq_ = in.seq;
    if (in.seq < waitSeq_) return;  // settling
    cal_.addReading(in.valid, in.hz);
    if (++got_ < AVG[speed_]) return;
    {
      const float v = low() + pt_;
      cal_.endPoint(pt_, ui_.host().voctCode(input_, v).clip() != 0 ||
                             voctcode::nearLimit(v, voctcode::minVolts(bipolar_), voctcode::maxVolts(bipolar_),
                                                 ui_.host().voctMargin()));
    }
    if (pt_ < cal_.span()) {
      setPoint(pt_ + 1, in.seq, SETTLE[speed_]);
      return;
    }
    cal_.analyse();
    {
      // v3.47.2: one bad note keeps the rest: the octaves that did work stay on the screen, and the
      // next sweep tries again. Only when nothing was measured is there something to tune first.
      int good = 0;
      for (int k = 0; k <= cal_.span(); k++) good += cal_.state(k) == VcoCal::PointState::Ok;
      if (!good) {
        backToTuning("nothing measured: " + problem(0));
        return;
      }
      const bool haveLow = cal_.state(0) == VcoCal::PointState::Ok;
      double lowOff = haveLow ? 1200.0 * std::log2(cal_.hz(0) / (440.0 * std::pow(2.0, (lowNote() - 69) / 12.0))) : 0;
      if (std::fabs(lowOff) > 100) {  // the scale trimmer moved the low note far away
        backToTuning(fmt("low note %+.0f ct off: retune to ", lowOff) + noteName(tuneNote()));
        return;
      }
    }
    if (single_) {
      running_ = false;
      setPoint(0, in.seq, 0);  // park at the low note
      return;
    }
    setPoint(0, in.seq, SETTLE[speed_] * 3);
  }
  void setPoint(int k, uint32_t seqNow, int settle) {
    pt_ = k;
    got_ = 0;
    cal_.beginPoint();
    ui_.host().trimVolts(input_, low() + k);
    waitSeq_ = seqNow + 1 + settle;  // +1: the reading running now is mixed
  }
  // The voltage of the lowest point. v3.32: never use the ends of the range, the DAC runs out of
  // codes there. At -5..+5 V it starts at C2 if that is possible (0 V = C4: from -2 V up), at 0..10 V
  // it starts at 1 V.
  float low() const {
    if (!bipolar_) return 1.0f;
    return (float)std::min(4 - span_, std::max(-4, (int)std::ceil((36 - ref_) / 12.0f)));
  }
  int lowNote() const { return ref_ + 12 * (int)low(); }  // ref_ = the note at 0 V
  int tuneNote() const { return ref_ + 12 * (int)voctcode::tuneVolts(bipolar_); }

  // ---- octave switch check
  int switchView(Canvas &c, const UiLive &l, int y) {
    const UiLive::Input &in = l.in[input_];
    if (waitSeq_ == 0) {  // hold the V/oct still in the middle of the range
      ui_.host().trimVolts(input_, 1.0f);
      waitSeq_ = 1;
    }
    if (in.seq != lastSeq_ && in.valid) {
      lastSeq_ = in.seq;
      hist_[nHist_++ % 4] = 1200.0 * std::log2(in.hz / 440.0);  // cents from A4
      if (nHist_ >= 4) {
        double lo = *std::min_element(hist_, hist_ + 4), hi = *std::max_element(hist_, hist_ + 4);
        if (hi - lo < cal_.config().jitterMax) {  // 1 s steady: a stable pitch
          double now = (lo + hi) / 2;
          if (haveStable_ && std::fabs(now - stable_) > 600) {  // the switch was flipped
            jump_ = now - stable_;
            haveJump_ = true;
          }
          stable_ = now;
          haveStable_ = true;
        }
      }
    }
    c.text(8, y + 4, in.valid ? noteName((int)std::lround(69 + 12 * std::log2(in.hz / 440.0))) + fmt("  %.2f Hz", in.hz)
                              : std::string("no signal"),
           col::TEXT);
    c.text(8, y + 24, "Flip the VCO's octave switch, wait 1 s.", col::DIM);
    if (haveJump_) {
      int oct = (int)std::lround(jump_ / 1200.0);
      double dev = jump_ - oct * 1200.0;
      uint16_t cc = std::fabs(dev) <= cal_.config().tol ? col::GOOD : col::WARN;
      c.text(8, y + 48, fmt("last step %+.0f oct", oct) + fmt("  %+.1f ct", dev), cc);
      c.text(8, y + 66, std::fabs(dev) <= cal_.config().tol ? "OCTAVE switch OK" : "adjust the OCTAVE trimmer", cc);
    }
    c.hline(0, y + 88, Canvas::W, col::LINE);
    return 91;
  }

  void loadRef() { ref_ = std::min(72, std::max(24, ui_.host().voctZeroNote(input_))); }
  void restart() {  // back to step 1 (tuning)
    cal_.reset(span_);
    waitSeq_ = 0;
    near_ = 0;
    retune_.clear();
    tuning_ = true;
    running_ = false;
    nHist_ = 0;
    haveStable_ = haveJump_ = false;
  }
  void startMeasuring() {
    // v3.30: you tuned at exactly 0 V, without the recenter offset. An old offset would come back
    // as soon as MIDI or a sequencer plays, and put every note off by the same amount.
    ui_.host().voctResetOffset(input_);
    cal_.reset(span_);
    waitSeq_ = 0;
    tuning_ = false;
    running_ = true;
    retune_.clear();
  }
  void backToTuning(const std::string &why) {
    restart();
    retune_ = why;
  }
  void switchInput(int v) {
    if (v == input_) return;
    ui_.host().trimVolts(input_, NAN);
    ui_.host().tunerClose(input_, 0);
    giveJackBack();
    input_ = v;
    takeJack();
    ui_.host().tunerOpen(input_);
    loadRef();
    restart();
  }
  // The calibration needs the V/oct jack of this input. If MIDI or the sequencer plays it,
  // switch it to Drift hold while this page is open, and back to what it was when you leave.
  void takeJack() {
    VoctFunc &f = ui_.settings().voct[input_];
    tookFrom_ = f;
    if (f == VoctFunc::Drift) return;
    f = VoctFunc::Drift;
    ui_.changed();
  }
  void giveJackBack() {
    VoctFunc &f = ui_.settings().voct[input_];
    if (tookFrom_ == VoctFunc::Drift || f != VoctFunc::Drift) return;
    f = tookFrom_;
    tookFrom_ = VoctFunc::Drift;
    ui_.changed();
  }
  VoctFunc tookFrom_ = VoctFunc::Drift;

  Ui &ui_;
  VcoCal cal_;
  int input_ = 0, mode_ = 0, single_ = 0, span_ = 5, speed_ = 2, ref_ = 36, pt_ = 0, got_ = 0;
  bool mute_ = true, running_ = false, bipolar_ = false, tuning_ = true;
  int near_ = 0;          // tuning step: readings in a row within 50 ct
  std::string retune_;    // why we went back to tuning
  uint32_t waitSeq_ = 0, lastSeq_ = 0;
  // octave switch
  double hist_[4] = {}, stable_ = 0, jump_ = 0;
  uint32_t nHist_ = 0;
  bool haveStable_ = false, haveJump_ = false;
};

// ---------------------------------------------------------------- v3.30 piano sweep
// Plays every key of the piano on one oscillator and draws how far each one is off
// (vcosweep.h does the measuring). The result goes to a logfile for that oscillator.
class SweepPage : public MenuPage {
 public:
  explicit SweepPage(Ui &ui) : MenuPage("Piano sweep"), ui_(ui) {
    add(std::make_unique<RunSweep>(*this));
    add(std::make_unique<Action>("Tune again", [this](Ui &) {
      sweep_.reset();
      msg_.clear();
    }))->showIf([this] { return sweep_.state() == S::Done || sweep_.state() == S::Failed; });
    // v3.33: raw sweep -> table -> sweep again with the table on, to see that it works
    add(std::make_unique<Action>("Use as correction", [this](Ui &) { useTable(); }))
        ->showIf([this] { return sweep_.state() == S::Done && !sweep_.corrected() && !used_; });
    add(std::make_unique<Choice>("Sweep", std::vector<std::string>{"raw", "with correction"},
                                 [this] { return (int)check_; }, [this](int v) { check_ = v; }))
        ->showIf([this] { return !busy() && ui_.host().voctLinState(input_) >= 2; });
    add(std::make_unique<Choice>("Correct when playing", std::vector<std::string>{"No", "Yes"},
                                 [this] { return ui_.host().voctLinState(input_) == 3 ? 1 : 0; },
                                 [this](int v) { ui_.host().setVoctLin(input_, v); }))
        ->showIf([this] { return !busy() && ui_.host().voctLinState(input_) >= 2; });
    add(std::make_unique<Choice>("Oscillator", std::vector<std::string>{"1 (input L)", "2 (input R)"},
                                 [this] { return input_; }, [this](int v) { switchInput(v); }));
    // The key 0 V should give: the 0 V note of this oscillator, the one you play with.
    std::vector<std::string> notes;
    for (int n = 24; n <= 72; n++) notes.push_back(noteName(n));
    add(std::make_unique<Choice>("Tune 0 V to", notes, [this] { return ref_ - 24; }, [this](int v) {
      ref_ = 24 + v;
      if (ui_.host().bipolar()) ui_.host().setVoctZeroNote(input_, ref_);
    }))->showIf([this] { return !busy(); });
    add(std::make_unique<Number>("Leave out at ends", [this] { return ui_.host().voctMargin() * 1000; },
                                 [this](float v) { ui_.host().setVoctMargin(v / 1000); }, 0, 500, 10,
                                 Number::Scale::Linear, "mV", 0))
        ->showIf([this] { return !busy(); });
  }
  bool keepAwake() const override { return sweep_.running(); }
  void enter(Ui &ui) override {
    MenuPage::enter(ui);
    msg_.clear();
    open();
    ui.host().calMute(true);  // an LFO on the FM input would spoil every reading
  }
  void leave(Ui &ui) override {
    sweep_.stop();
    ui.host().calMute(false);
    close();
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    const UiLive::Input &in = l.in[input_];
    const bool blocked = l.drift[input_].external;  // MIDI or a sequencer still has the jack
    if (wanted_ && !blocked) {
      wanted_ = false;
      bipolar_ = l.bipolar;
      const int input = input_;
      UiHost &host = ui_.host();
      sweep_.start(voctcode::minVolts(l.bipolar), voctcode::maxVolts(l.bipolar), in.seq,
                   [&host, input](float v) { return host.voctCode(input, v); }, host.voctMargin(),
                   check_ && host.voctLinState(input) >= 2
                       ? VcoSweep::Add([&host, input](float v) { return host.voctLin(input, v); }) : nullptr);
      used_ = false;
      out_ = NAN;
    }
    if (sweep_.running() && l.bipolar != bipolar_) {
      sweep_.stop();
      msg_ = "SW3 setting changed: stopped";
    }
    if (sweep_.running()) {
      if (sweep_.feed(in.valid, in.hz, in.seq)) finish(l);
    }
    // At rest 0 V (1 V with SW3 at 0..10): that is where you tune the oscillator
    const float v = sweep_.running() ? sweep_.jackVolts() : voctcode::tuneVolts(l.bipolar);
    if (v != out_) ui_.host().trimVolts(input_, out_ = v);

    if (sweep_.state() == S::Idle && !wanted_) tuneView(c, l, y);
    else graph(c, y + 4, 84);
    text(c, l, in, y + 94);
    c.hline(0, y + 130, Canvas::W, col::LINE);
    return 133;
  }

 private:
  using S = VcoSweep::State;
  using K = VcoSweep::Key;
  class RunSweep : public Item {
   public:
    explicit RunSweep(SweepPage &p) : Item(""), p_(p) {}
    std::string label() const override { return p_.sweep_.running() || p_.wanted_ ? "Stop" : "Start the sweep"; }
    void press(Ui &) override { p_.startStop(); }

   private:
    SweepPage &p_;
  };

  bool busy() const { return sweep_.running() || wanted_; }
  void useTable() {
    VcoTable t;
    UiHost &h = ui_.host();
    msg_ = VcoTable::make(sweep_, h.voctZeroNote(input_), h.bipolar(), h.voctSwapped(), t);
    if (!msg_.empty()) return;
    if (!h.saveVoctTable(input_, t)) {
      msg_ = "could NOT save it";
      return;
    }
    h.voctResetOffset(input_);  // the old recenter offset would come on top of it
    used_ = check_ = true;
    msg_ = "in use. Sweep again to check";
  }
  void startStop() {
    msg_.clear();
    if (sweep_.running() || wanted_) {
      wanted_ = false;
      sweep_.stop();
      msg_ = "stopped, nothing saved";
    } else {
      wanted_ = true;
    }
  }

  // v3.31.1 before the sweep: tune the oscillator while the jack sits at 0 V. Not needed for the
  // measurement itself (that compares every key with 0 V), but then the keys in the logfile are
  // the ones you will play.
  void tuneView(Canvas &c, const UiLive &l, int y) {
    const UiLive::Input &in = l.in[input_];
    const int volts = (int)voctcode::tuneVolts(l.bipolar), note = ref_ + 12 * volts;
    c.text(8, y + 4, fmt("Tune %.0f V to ", volts) + noteName(note) + " with the VCO's knob", col::TEXT);
    if (!in.valid || in.hz <= 0) return;
    const double midi = 69 + 12 * std::log2(in.hz / 440.0), off = (midi - note) * 100;
    const uint16_t cc = std::fabs(off) <= 2 ? col::GOOD : std::fabs(off) < 50 ? col::WARN : col::BAD;
    c.text(8, y + 32, noteName((int)std::lround(midi)), col::TEXT, Font::Big);
    if (std::fabs(off) < 1200) c.text(110, y + 32, fmt("%+.1f ct", off), cc, Font::Big);
    else c.text(110, y + 40, fmt("%+.1f octaves off", off / 1200), cc);
    // A needle: the middle is right, the ends are 50 cents away
    const int mid = Canvas::W / 2, half = 140, x = mid + (int)std::lround(std::min(50.0, std::max(-50.0, off)) / 50 * half);
    c.hline(mid - half, y + 80, 2 * half + 1, col::LINE);
    c.vline(mid, y + 74, 13, col::DIM);
    c.fillRect(x - 1, y + 74, 3, 13, cc);
  }

  // One bar per key, up = too high. The scale follows the largest error (at least 5 cents).
  void graph(Canvas &c, int y, int h) {
    const int mid = y + h / 2, x0 = 28, step = 3;
    int at = 0;
    const float full = std::max(5.0f, std::ceil(std::fabs(sweep_.worst(&at)) / 5) * 5);
    c.hline(x0, mid, VcoSweep::KEYS * step, col::LINE);
    c.text(4, y - 4, fmt("+%.0f", full), col::DIM, Font::Small);
    c.text(4, y + h - 12, fmt("-%.0f", full), col::DIM, Font::Small);
    for (int m = VcoSweep::KEY_LO; m <= VcoSweep::KEY_HI; m++) {
      const auto &r = sweep_.result(m);
      const int x = x0 + (m - VcoSweep::KEY_LO) * step;
      if (m % 12 == 0) c.vline(x, mid - 3, 7, col::DIM);  // the C's
      if (r.state == K::Edge || r.state == K::Clipped) {
        c.fillRect(x, mid - 1, 2, 3, col::DIM);  // measured, but not used
      } else if (r.state == K::Ok) {
        const int d = (int)std::lround(r.error / full * (h / 2));
        const float e = std::fabs(r.error);
        c.fillRect(x, d > 0 ? mid - d : mid, 2, std::max(1, std::abs(d)), e <= 3 ? col::GOOD : e <= 10 ? col::WARN : col::BAD);
      } else if (r.state == K::NoSignal || r.state == K::Unsteady) {
        c.fillRect(x, mid - 1, 2, 3, col::BAD);
      }
      if (sweep_.state() == S::Keys && m == sweep_.key()) c.vline(x, y, h, col::ACCENT);
    }
  }

  void text(Canvas &c, const UiLive &l, const UiLive::Input &in, int y) {
    if (wanted_) {
      c.text(8, y, "waiting for the V/oct jack ...", col::DIM);
      return;
    }
    switch (sweep_.state()) {
      case S::Reference: c.text(8, y, "measuring the reference ...", col::TEXT); break;
      case S::Again: c.text(8, y, "reference again: did it drift?", col::TEXT); break;
      case S::Keys: {
        const int left = (sweep_.high() - sweep_.key()) * 7 / 4 + 4;  // 1.75 s per key
        c.text(8, y, noteName(sweep_.key()) + fmt("  %.2f V", sweep_.volts()), col::TEXT);
        c.text(Canvas::W - 8, y, fmt("%.0f s left", left), col::DIM, Font::Small, Align::Right);
        break;
      }
      case S::Done: {
        int at = 0;
        const float w = sweep_.worst(&at);
        c.text(8, y, (sweep_.corrected() ? "corr. " : "") + fmt("%.0f keys, ", sweep_.count(K::Ok)) + fmt("worst %+.1f ct", w) + (at ? " at " + noteName(at) : ""), col::TEXT);
        const int bad = sweep_.count(K::NoSignal) + sweep_.count(K::Unsteady);
        if (std::fabs(sweep_.drift()) > 3)
          c.text(8, y + 17, fmt("drifted %+.1f ct: warm up, sweep again", sweep_.drift()), col::WARN);
        else
        {
          const int edge = sweep_.count(K::Edge) + sweep_.count(K::Clipped);
          const auto o = sweep_.octaves();
          if (!sweep_.corrected() && msg_ != "saved") c.text(8, y + 17, msg_, used_ ? col::GOOD : col::WARN);
          else c.text(8, y + 17, bad ? fmt("%.0f keys failed. ", bad) + msg_
                                : fmt("octaves %+.1f ct, ", o.mean) + (edge ? fmt("%.0f at limit, ", edge) : "") + msg_,
                 bad ? col::WARN : col::DIM);
        }
        break;
      }
      case S::Failed: c.text(8, y, "no steady signal: check the cables", col::BAD); break;
      default:
        if (!in.valid) {
          c.text(8, y, whyNoPitch(in), col::WARN);
        } else {
          const int z = (int)std::lround(69 + 12 * std::log2(in.hz / 440.0f)) - 12 * (int)voctcode::tuneVolts(l.bipolar);
          const int lo = std::max<int>(VcoSweep::KEY_LO, z - (l.bipolar ? 60 : 0));
          const int hi = std::min<int>(VcoSweep::KEY_HI, z + (l.bipolar ? 60 : 120));
          c.text(8, y, "0 V = " + noteName(z) + ", sweeps " + noteName(lo) + ".." + noteName(hi), col::TEXT);
          if (msg_.empty() && !l.bipolar) c.text(8, y + 17, "SW3 at 0..10 V: no lower keys", col::DIM);
        }
        if (!msg_.empty()) c.text(8, y + 17, msg_, col::DIM);
    }
  }

  void finish(const UiLive &l) {
    if (sweep_.state() != S::Done) return;
    const std::string t = "VCO " + std::to_string(input_ + 1) + ", piano sweep, SW3 " + (l.bipolar ? "-5..+5 V" : "0..10 V");
    msg_ = ui_.host().saveSweep(input_, sweep_.csv(t), sweep_.corrected()) ? "saved" : "could NOT save the logfile";
  }

  // The sweep needs the V/oct jack of this oscillator: borrowed, as in the calibration
  void open() {
    VoctFunc &f = ui_.settings().voct[input_];
    tookFrom_ = f;
    if (f != VoctFunc::Drift) {
      f = VoctFunc::Drift;
      ui_.changed();
    }
    ui_.host().tunerOpen(input_);
    sweep_.reset();
    out_ = NAN;
    used_ = check_ = false;
    ref_ = std::min(72, std::max(24, ui_.host().voctZeroNote(input_)));
  }
  void close() {
    wanted_ = false;
    ui_.host().trimVolts(input_, NAN);
    ui_.host().tunerClose(input_, 0);
    VoctFunc &f = ui_.settings().voct[input_];
    if (tookFrom_ != VoctFunc::Drift && f == VoctFunc::Drift) {
      f = tookFrom_;
      ui_.changed();
    }
    tookFrom_ = VoctFunc::Drift;
  }
  void switchInput(int v) {
    if (v == input_) return;
    close();
    input_ = v;
    msg_.clear();
    open();
  }

  Ui &ui_;
  VcoSweep sweep_;
  VoctFunc tookFrom_ = VoctFunc::Drift;
  int input_ = 0, ref_ = 36;
  bool wanted_ = false, bipolar_ = true;
  bool check_ = false;  // sweep with the table on
  bool used_ = false;   // the table was made from this sweep
  float out_ = NAN;  // the voltage on the jack now
  std::string msg_;
};

// ---------------------------------------------------------------- oscillator monitor (v3.41)
// Switch it on and it listens to both oscillators, whatever plays them (oscmon.h has the maths). It never
// changes their voltage. Each half of the picture is one oscillator.
class MonitorPage : public MenuPage {
 public:
  explicit MonitorPage(Ui &ui) : MenuPage("Oscillator monitor"), ui_(ui) {
    add(std::make_unique<Choice>("Monitor", std::vector<std::string>{"off", "on"}, [this] { return on() ? 1 : 0; },
                                 [this](int v) { set(v == 1, limit()); }));
    add(std::make_unique<Number>("Warn above", [this] { return limit(); }, [this](float v) { set(on(), v); }, 0, 50, 1,
                                 Number::Scale::Linear, "ct (0 = never)", 0));
    add(std::make_unique<Action>("Start again from 0", [this](Ui &u) {
      for (int i = 0; i < 2; i++) u.host().monitorRestart(i);
    }))->showIf([this] { return on(); });
  }

 protected:
  int header(Canvas &c, const UiLive &, int y) override {
    for (int i = 0; i < 2; i++) half(c, i, ui_.host().monitor(i), y + i * 64);
    c.hline(0, y + 130, Canvas::W, col::LINE);
    return 133;
  }

 private:
  // Both oscillators have the same settings: one switch is enough
  bool on() const { return ui_.host().monitor(0).on(); }
  float limit() const { return ui_.host().monitor(0).limit(); }
  void set(bool on, float limit) {
    for (int i = 0; i < 2; i++) ui_.host().monitorSet(i, on, limit);
  }

  void half(Canvas &c, int i, const OscMon &m, int y) {
    if (i) c.hline(0, y, Canvas::W, col::LINE);
    c.text(8, y + 4, "Osc " + std::to_string(i + 1), col::DIM);
    if (!m.on()) {
      c.text(70, y + 4, "off", col::DIM);
      return;
    }
    const bool stable = m.state() == OscMon::State::Stable;
    if (!stable)
      c.text(70, y + 4, m.state() == OscMon::State::Waiting ? "waits for 5 s on one note"
                                                              : std::string("no signal on input ") + (i ? "R" : "L"), col::DIM);
    if (!m.started()) return;
    if (stable) {
      const uint32_t s = m.seconds();
      c.text(70, y + 4, s < 60 ? fmt("%.0f s", s) : s < 3600 ? fmt("%.0f min", s / 60) : s < 172800 ? fmt("%.1f hours", s / 3600.0f)
                                                                                        : fmt("%.1f days", s / 86400.0f), col::DIM);
    }
    // Dim = the last measurement, not what sounds now
    c.text(8, y + 24, noteName(m.note()), stable ? col::TEXT : col::DIM, Font::Big);
    c.text(70, y + 22, fmt("%+.1f ct off", m.deviation()), !stable ? col::DIM : m.warning() ? col::WARN : col::TEXT);
    c.text(70, y + 42, fmt("drift %+.1f ct", m.drift()), stable ? col::TEXT : col::DIM);
    if (stable) graph(c, m, 196, y + 24, 116, 34);
  }

  // The drift since the start. The scale follows the largest one (at least 5 cents).
  static void graph(Canvas &c, const OscMon &m, int x0, int y, int w, int h) {
    const float full = std::max(5.0f, std::ceil(std::max(-m.low(), m.high()) / 5) * 5);
    const int mid = y + h / 2;
    c.text(Canvas::W - 8, y - 20, fmt("+-%.0f ct", full), col::DIM, Font::Small, Align::Right);
    c.hline(x0, mid, w, col::LINE);
    int before = mid;
    for (int i = 0; i < m.points(); i++) {
      const int at = mid - (int)std::lround(std::min(full, std::max(-full, m.point(i))) / full * (h / 2));
      const int x = x0 + i * w / OscMon::POINTS, next = x0 + (i + 1) * w / OscMon::POINTS;
      if (i) c.vline(x, std::min(before, at), std::abs(at - before) + 1, col::ACCENT);
      c.hline(x, at, next - x, col::ACCENT);
      before = at;
    }
  }

  Ui &ui_;
};

// ---------------------------------------------------------------- multi-octave drift (v3.47)
// The 24-hour test of octdrift.h. This page only shows it and starts or stops it: the test itself runs
// in the control task, so you can leave this page and the screen may go off.
// v3.49.1: the test with six notes and the one with all 88 keys each have their own page (keys = the second).
// v3.59: and the thermal validation (ab): the 88 keys raw and compensated.
class OctDriftPage : public MenuPage {
 public:
  OctDriftPage(Ui &ui, bool keys, bool ab = false)
      : MenuPage(ab ? "Thermal A/B test" : keys ? "88-key drift" : "Multi-octave drift"), ui_(ui), keys_(keys), ab_(ab) {
    using octdrift::State;
    add(std::make_unique<Action>("Tune both to C4 at 0 V", [this](Ui &u) { msg_ = u.host().octTune(); }))
        ->showIf([this] { return st_.state == State::Off; });
    add(std::make_unique<Action>("Start the test", [this](Ui &u) { msg_ = u.host().octStart(cfg_); }))
        ->showIf([this] { return st_.state != State::Running; });
    add(std::make_unique<Choice>("Show", std::vector<std::string>{"overview", "notes", "octaves"}, [this] { return view_; },
                                 [this](int v) { view_ = v; }))->showIf([this] { return st_.have && !st_.cfg.keys && (!keys_ || st_.state == State::Running); });
    add(std::make_unique<Number>("Every", [this] { return cfg_.intervalS / 60.0f; },
                                 [this](float v) { cfg_.intervalS = (uint32_t)std::lround(v) * 60; }, 1, 60, 1,
                                 Number::Scale::Linear, "min", 0))->showIf([this] { return st_.state != State::Running; });
    add(std::make_unique<Number>("For", [this] { return cfg_.durationS / 3600.0f; },
                                 [this](float v) { cfg_.durationS = (uint32_t)std::lround(v) * 3600; }, 0, 336, 1,
                                 Number::Scale::Linear, "h (0 = no end)", 0))->showIf([this] { return st_.state != State::Running; });
    add(std::make_unique<Number>("Settle", [this] { return (float)cfg_.settleMs; },
                                 [this](float v) { cfg_.settleMs = (uint32_t)std::lround(v / 250) * 250; }, 250, 5000, 250,
                                 Number::Scale::Linear, "ms per note", 0))->showIf([this] { return st_.state != State::Running; });
    if (ab_) {
      add(std::make_unique<Choice>("Calculation", std::vector<std::string>{"plain formula", "exact", "in turns"}, [this] { return ui_.host().thermalCalc(); },
                                   [this](int v) { ui_.host().setThermalCalc(v); }))->showIf([this] { return st_.state != State::Running; });
      add(std::make_unique<Choice>("Correct while playing", std::vector<std::string>{"off", "on"}, [this] { return ui_.host().thermalPlay() ? 1 : 0; },
                                   [this](int v) { ui_.host().setThermalPlay(v == 1); }))->showIf([this] { return st_.state == State::Off; });
    }
    // At the end of the list and behind a question: one wrong push would end a day of measuring
    add(std::make_unique<Choice>("Stop", std::vector<std::string>{"no", "yes, stop"}, [] { return 0; }, [this](int v) {
      if (v == 1) ui_.host().octStop();
    }))->showIf([this] { return st_.state != State::Off; });
  }
  void enter(Ui &ui) override {
    MenuPage::enter(ui);
    st_ = ui.host().octStatus();
    cfg_ = mine() ? st_.cfg : octdrift::Plan::standard(keys_, ab_);
    msg_.clear();
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    using octdrift::State;
    st_ = ui_.host().octStatus();
    const octdrift::Status &s = st_;
    int ry = y + 2;
    auto row = [&](const std::string &a, const std::string &b, uint16_t colour) {
      c.text(8, ry, a, colour);
      c.text(Canvas::W - 8, ry, b, colour, Font::Small, Align::Right);
      ry += 17;
    };
    const std::string note = !msg_.empty() ? msg_ : s.note;
    if (s.state == State::Running) {
      msg_.clear();
      row("Running " + clock(s.elapsedS / 60) + (s.cfg.durationS ? " / " + clock(s.cfg.durationS / 60) : ""),
          s.climateOk ? fmt("%.2f C", s.tempC) : std::string("no temperature"), col::TEXT);
      const uint32_t all = octdrift::planned(s.cfg);
      row("Sweeps " + std::to_string(s.done) + (all ? " / " + std::to_string(all) : "") +
              (s.failed ? ", " + std::to_string(s.failed) + " bad" : ""),
          s.step < 0      ? "next " + clock(s.nextS)
          : !s.cfg.keys ? std::string("measures ") + octdrift::NOTE_NAMES[s.step]
                        : noteName(s.key) + (s.down ? " down " : " up ") + std::to_string(s.step + 1) + "/" + std::to_string(s.steps),
          s.failed ? col::WARN : col::DIM);
    } else if (s.state == State::Tuning) {
      row("Turn both oscillators to C4", "0 V", col::TEXT);
      for (int o = 0; o < 2; o++) {
        const float ct = s.nowCt[o];
        const bool near = std::fabs(ct) < 100;
        const std::string how = std::isnan(ct) ? (l.in[o].vpp > 0.05f ? "too low" : "no signal") : near ? fmt("%+.1f ct", ct) : fmt("%+.2f oct", ct / 1200);
        c.text(8, ry + 8, "VCO " + std::to_string(o + 1), col::DIM);
        c.text(80, ry, how, near && std::fabs(ct) < 3 ? col::ACCENT : col::TEXT, Font::Big);
        ry += 38;
      }
      return end(c, note, ry, y);
    } else {
      const bool have = mine() && s.done;  // the last test was one of this kind
      row(have ? "Last test" : "Not running", have ? std::to_string(s.done) + " sweeps" : "", col::DIM);
    }
    if (s.cfg.ab && (s.state == State::Running || (ab_ && s.done))) {
      abTable(c, s, ry);
    } else if (s.cfg.keys && !s.cfg.ab && (s.state == State::Running || (keys_ && !ab_ && s.done))) {
      keyTable(c, s, ry);
    } else if (s.have && (!keys_ || s.state == State::Running)) {
      table(c, s, ry);
    } else if (s.state == State::Off) {
      row(ab_ ? "Every key twice: raw, and corrected for" : keys_ ? "A0 to C8 on both oscillators, with raw" : "C2 to C7 on both oscillators, with raw", "", col::DIM);
      row(ab_ ? "temperature. V/oct to the VCOs, their" : "voltages. V/oct to the VCOs, their", "", col::DIM);
      row("sound to IN L and R. SW3 at -5..+5 V.", "", col::DIM);
    }
    return end(c, note, ry, y);
  }

 private:
  bool mine() const { return st_.cfg.keys == keys_ && st_.cfg.ab == ab_; }
  // The thermal validation: how far off without and with the correction, in the last sweep
  void abTable(Canvas &c, const octdrift::Status &s, int &ry) const {
    const abtest::Live l = ui_.host().abLive();
    ry += 3;
    auto line = [&](const char *name, const std::string &a, const std::string &b, uint16_t colour) {
      c.text(8, ry, name, col::DIM);
      c.text(200, ry, a, colour, Font::Small, Align::Right);
      c.text(300, ry, b, colour, Font::Small, Align::Right);
      ry += 16;
    };
    auto num = [](bool have, float v, const char *f = "%.2f") { return !have || std::isnan(v) ? std::string("--") : fmt(f, v); };
    if (!std::isnan(l.filteredC)) {
      c.text(8, ry, fmt("%+.2f C vs table", l.filteredC - l.refTemp), l.beyond ? col::ACCENT : col::DIM);
      c.text(Canvas::W - 8, ry, l.beyond ? "outside range" : thermal::trend(l.rate), l.beyond ? col::ACCENT : col::DIM, Font::Small, Align::Right);
      ry += 16;
    }
    line("cents", "VCO1", "VCO2", col::DIM);
    line("Raw RMS", num(l.haveSweep, l.rawRms[0]), num(l.haveSweep, l.rawRms[1]), col::TEXT);
    line("Corrected RMS", num(l.haveSweep, l.compRms[0]), num(l.haveSweep, l.compRms[1]), col::TEXT);
    line("95 % within", num(l.haveSweep, l.p95[0]), num(l.haveSweep, l.p95[1]), col::TEXT);
    line("Largest error", num(l.haveSweep, l.max[0]), num(l.haveSweep, l.max[1]), col::TEXT);
    line("Better by", num(l.haveSweep, l.better[0], "%.1f %%"), num(l.haveSweep, l.better[1], "%.1f %%"), col::TEXT);
    const std::string took = s.tookS ? "1 sweep = " + clock(s.tookS) + ", " : "";
    c.text(8, ry, took + fmt("%.1f MB", s.fileKb / 1024.0f) + (s.sd ? " on SD" : " on flash") + (s.missed ? ", " + std::to_string(s.missed) + " missed" : ""), col::DIM);
    ry += 16;
  }
  static std::string clock(uint32_t v) {
    char b[16];
    snprintf(b, sizeof b, "%02u:%02u", (unsigned)(v / 60), (unsigned)(v % 60));
    return b;
  }
  static int end(Canvas &c, const std::string &note, int ry, int y) {
    if (!note.empty()) {
      c.text(8, ry, note.substr(0, 38), col::WARN);
      ry += 17;
    }
    c.hline(0, ry + 2, Canvas::W, col::LINE);
    return ry + 5 - y;
  }
  static std::string ct(double v) { return std::isnan(v) ? "--" : fmt("%+.1f", (float)v); }

  // The 88 keys: how the measuring goes, and three numbers of the last sweep
  void keyTable(Canvas &c, const octdrift::Status &s, int &ry) const {
    ry += 3;
    auto line = [&](const char *name, const std::string &a, const std::string &b, uint16_t colour) {
      c.text(8, ry, name, col::DIM);
      c.text(200, ry, a, colour, Font::Small, Align::Right);
      c.text(300, ry, b, colour, Font::Small, Align::Right);
      ry += 16;
    };
    auto fine = [](float v) { return std::isnan(v) ? std::string("--") : fmt("%+.2f", v); };
    auto part = [&](int o) {
      const uint32_t all = s.good[o] + s.bad[o];
      return all ? fmt("%.1f %%", 100.0f * s.good[o] / all) : std::string("--");
    };
    line("", "VCO1", "VCO2", col::DIM);
    line("Good notes", part(0), part(1), s.bad[0] + s.bad[1] ? col::WARN : col::TEXT);
    line("C4 drift", ct(s.refDrift[0]), ct(s.refDrift[1]), col::TEXT);
    line("RMS error", fine(s.rms[0]), fine(s.rms[1]), col::TEXT);
    line("ct / octave", fine(s.perOct[0]), fine(s.perOct[1]), col::TEXT);
    const std::string took = s.tookS ? "1 sweep = " + clock(s.tookS) + ", " : "";
    c.text(8, ry, took + (s.fileKb < 1000 ? std::to_string(s.fileKb) + " KB" : fmt("%.1f MB", s.fileKb / 1024.0f)) + (s.sd ? " on SD" : " on flash") +
                      (s.missed ? ", " + std::to_string(s.missed) + " missed" : ""), col::DIM);
    ry += 16;
  }

  void table(Canvas &c, const octdrift::Status &s, int &ry) const {
    ry += 3;
    auto cell = [&](int x, const std::string &t, uint16_t colour) { c.text(x, ry, t, colour, Font::Small, Align::Right); };
    auto line = [&](const std::string &name, double a, double b, bool fine = false) {
      c.text(8, ry, name, col::DIM);
      int x = 200;
      for (double v : {a, b}) {
        cell(x, std::isnan(v) ? "--" : fine ? fmt("%+.2f", (float)v) : ct(v), col::TEXT);
        x += 100;
      }
      ry += 16;
    };
    if (view_ == 1) {  // every note: how far off, and how much of that came since the first sweep
      c.text(8, ry, "ct", col::DIM);
      cell(120, "VCO1", col::DIM), cell(180, "drift", col::DIM), cell(252, "VCO2", col::DIM), cell(312, "drift", col::DIM);
      ry += 16;
      for (int i : octdrift::LADDER) {
        c.text(8, ry, octdrift::NOTE_NAMES[i], col::DIM);
        for (int o = 0; o < 2; o++) {
          const bool ok = s.last.step[i].osc[o].valid();
          cell(o ? 252 : 120, ct(octdrift::errorCents(s.last, o, i)), ok ? col::TEXT : col::WARN);
          cell(o ? 312 : 180, ct(s.drift[o][i]), ok ? col::TEXT : col::WARN);
        }
        ry += 16;
      }
      return;
    }
    c.text(8, ry, "ct", col::DIM);
    cell(200, "VCO1", col::DIM), cell(300, "VCO2", col::DIM);
    ry += 16;
    if (view_ == 2) {
      for (int k = 0; k < octdrift::OCTAVES; k++)
        line(std::string(octdrift::NOTE_NAMES[k + 1]) + "-" + octdrift::NOTE_NAMES[k + 2], octdrift::octaveError(s.last, 0, k),
             octdrift::octaveError(s.last, 1, k), true);
      return;
    }
    line("C4 drift", s.drift[0][0], s.drift[1][0]);
    line("Span drift", s.spanDrift[0], s.spanDrift[1]);
    line("ct / octave", octdrift::spanError(s.last, 0) / octdrift::OCTAVES, octdrift::spanError(s.last, 1) / octdrift::OCTAVES, true);
  }

  Ui &ui_;
  octdrift::Status st_;
  octdrift::Plan cfg_;
  const bool keys_, ab_;
  int view_ = 0;
  std::string msg_;
};

// ---------------------------------------------------------------- Quick Cal and scale trim (v3.61)
// Somebody turned the SCALE screw? This measures what is left, and the trim takes it off (quickcal.h). The
// numbers can also be turned by hand: you hear it at once when "Correct while playing" is on.
class QuickPage : public MenuPage {
 public:
  explicit QuickPage(Ui &ui) : MenuPage("Quick Cal"), ui_(ui) {
    using thermal::Adjust;
    add(std::make_unique<Action>("Measure (45 s)", [this](Ui &u) { msg_ = u.host().quickStart(); }))->showIf([this] { return !l_.busy(); });
    add(std::make_unique<Action>("Use the suggestion", [this](Ui &u) { msg_ = u.host().quickApply(); }))->showIf([this] { return l_.canApply(); });
    add(std::make_unique<Action>("Stop", [](Ui &u) { u.host().octStop(); }))->showIf([this] { return l_.busy(); });
    auto idle = [this] { return !l_.busy(); };
    add(std::make_unique<Choice>("Correct while playing", std::vector<std::string>{"off", "on"}, [this] { return ui_.host().thermalPlay() ? 1 : 0; },
                                 [this](int v) { ui_.host().setThermalPlay(v == 1); }))->showIf(idle);
    add(std::make_unique<Choice>("Oscillator", std::vector<std::string>{"VCO 1", "VCO 2"}, [this] { return osc_; }, [this](int v) { osc_ = v; }))->showIf(idle);
    auto trim = [this] { return slope().trim; };
    auto setTrim = [this](float v) { change([&](Adjust &a) { a.trim[osc_] = v; }); };
    add(std::make_unique<Number>("Scale trim", trim, setTrim, -thermal::MAX_TRIM, thermal::MAX_TRIM, 0.5f, Number::Scale::Linear, "ct/oct", 2))->showIf(idle);
    add(std::make_unique<Number>("Scale trim, fine", trim, setTrim, -thermal::MAX_TRIM, thermal::MAX_TRIM, 0.01f, Number::Scale::Linear, "ct/oct", 2))->showIf(idle);
    add(std::make_unique<Number>("Pitch offset", [this] { return offset_[osc_]; }, [this](float v) { ui_.host().voctSetOffset(osc_, offset_[osc_] = v); }, -100, 100,
                                 0.1f, Number::Scale::Linear, "ct", 1))->showIf(idle);
    add(std::make_unique<Number>("Per degree", [this] { return slope().scale; }, [this](float v) { change([&](Adjust &a) { a.coef[osc_] = v; }); },
                                 -thermal::MAX_COEF, thermal::MAX_COEF, 0.01f, Number::Scale::Linear, "ct/oct/C", 2))->showIf(idle);
    add(std::make_unique<Number>("Table made at", [this] { return slope().refTemp; }, [this](float v) { change([&](Adjust &a) { a.refTemp[osc_] = v; }); },
                                 thermal::MIN_REF, thermal::MAX_REF, 0.1f, Number::Scale::Linear, "C", 1))->showIf(idle);
    add(std::make_unique<Action>("Undo the last change", [](Ui &u) { u.host().undoAdjust(); }))->showIf([this] { return !l_.busy() && ui_.host().canUndoAdjust(); });
    add(std::make_unique<Action>("Trim back to 0", [this](Ui &) { change([&](Adjust &a) { a.trim[osc_] = 0; }, "trim reset"); }))->showIf(idle);
    add(std::make_unique<Action>("Temperature as in table", [this](Ui &) {
      change([&](Adjust &a) { a.coef[osc_] = a.refTemp[osc_] = NAN; }, "temperature numbers reset");
    }))->showIf(idle);
  }
  void enter(Ui &ui) override {
    MenuPage::enter(ui);
    l_ = ui.host().quickLive();
    msg_.clear();
  }
  bool keepAwake() const override { return l_.busy(); }

 protected:
  int header(Canvas &c, const UiLive &live, int y) override {
    using quickcal::Phase;
    l_ = ui_.host().quickLive();
    for (int o = 0; o < 2; o++) offset_[o] = live.drift[o].offsetV * 1200;
    int ry = y + 2;
    auto line = [&](const std::string &name, const std::string &a, const std::string &b, uint16_t colour) {
      c.text(8, ry, name, col::DIM);
      c.text(220, ry, a, colour, Font::Small, Align::Right);
      c.text(312, ry, b, colour, Font::Small, Align::Right);
      ry += 16;
    };
    auto num = [](double v, const char *f = "%+.2f") { return std::isnan(v) ? std::string("--") : std::fabs(v) < 0.005 ? std::string("0.00") : fmt(f, (float)v); };
    if (l_.busy()) {
      msg_.clear();
      const int all = quickcal::PASSES * quickcal::STEPS;
      c.text(8, ry, std::string(l_.phase == Phase::Verifying ? "Checking the new trim: " : "Measuring: ") + noteName(l_.key), col::TEXT);
      c.text(312, ry, std::to_string(l_.done + 1) + " / " + std::to_string(all), col::TEXT, Font::Small, Align::Right);
      ry += 18;
      c.rect(8, ry, 304, 6, col::LINE);
      c.fillRect(8, ry, 304 * l_.done / all, 6, col::ACCENT);
      ry += 12;
    }
    if (!l_.busy()) line("cents", "VCO1", "VCO2", col::DIM);
    const thermal::Slope s[2] = {ui_.host().thermalSlope(0), ui_.host().thermalSlope(1)};
    if (l_.phase == Phase::Suggest || l_.phase == Phase::Verified || l_.phase == Phase::Failed) {
      const bool check = l_.phase == Phase::Verified;
      line("Off per octave", num(l_.now[0].slope), num(l_.now[1].slope), col::TEXT);
      line("Trim, now", num(s[0].trim), num(s[1].trim), col::TEXT);
      if (check) line("RMS before", num(l_.before[0], "%.2f"), num(l_.before[1], "%.2f"), col::TEXT);
      else line("Trim, suggested", num(l_.now[0].suggested), num(l_.now[1].suggested), col::ACCENT);
      line(check ? "RMS promised" : "RMS now", num(check ? l_.predicted[0] : l_.now[0].rms, "%.2f"), num(check ? l_.predicted[1] : l_.now[1].rms, "%.2f"), col::TEXT);
      line(check ? "RMS measured" : "RMS with that", num(check ? l_.now[0].rms : l_.now[0].predicted, "%.2f"),
           num(check ? l_.now[1].rms : l_.now[1].predicted, "%.2f"), check ? col::ACCENT : col::TEXT);
      for (int o = 0; o < 2; o++) {
        const quickcal::Verdict v = l_.now[o].verdict;
        if (v == quickcal::Verdict::None || v == quickcal::Verdict::Good || v == quickcal::Verdict::Adjust) continue;
        c.text(8, ry, ("VCO" + std::to_string(o + 1) + ": " + quickcal::text(v)).substr(0, 38), col::WARN);
        ry += 16;
      }
    } else if (!l_.busy()) {
      line("Trim per octave", num(s[0].trim), num(s[1].trim), col::TEXT);
      line("Gives at C2", num(s[0].trim * -2), num(s[1].trim * -2), col::TEXT);
      line("Gives at C6", num(s[0].trim * 2), num(s[1].trim * 2), col::TEXT);
      line("Gives at C8", num(s[0].trim * 4), num(s[1].trim * 4), col::TEXT);
    }
    const std::string note = !msg_.empty() ? msg_ : l_.note;
    if (!note.empty()) c.text(8, ry, note.substr(0, 38), col::WARN), ry += 17;
    c.hline(0, ry + 2, Canvas::W, col::LINE);
    return ry + 5 - y;
  }

 private:
  thermal::Slope slope() const { return ui_.host().thermalSlope(osc_); }
  template <typename F>
  void change(F f, const char *why = "by hand") {
    thermal::Adjust a = ui_.host().thermalAdjust();
    f(a);
    ui_.host().setThermalAdjust(a, why);
  }
  Ui &ui_;
  quickcal::Live l_;
  float offset_[2] = {0, 0};
  int osc_ = 0;
  std::string msg_;
};

// ---------------------------------------------------------------- the warm-up test (v3.62, warmup.h)
class WarmupPage : public MenuPage {
 public:
  explicit WarmupPage(Ui &ui) : MenuPage("Warm-up test"), ui_(ui) {
    auto idle = [this] { return !l_.running; };
    add(std::make_unique<Action>("Arm for next power on", [this](Ui &u) { msg_ = u.host().warmArm(true, cfg_); }))->showIf([this] { return !l_.running && !l_.armed; });
    add(std::make_unique<Action>("Disarm", [this](Ui &u) { msg_ = u.host().warmArm(false, cfg_); }))->showIf([this] { return !l_.running && l_.armed; });
    add(std::make_unique<Action>("Start now", [this](Ui &u) { msg_ = u.host().warmStart(cfg_); }))->showIf(idle);
    add(std::make_unique<Action>("Stop", [](Ui &u) { u.host().octStop(); }))->showIf([this] { return l_.running; });
    add(std::make_unique<Number>("Duration", [this] { return cfg_.durationS / 60.0f; }, [this](float v) { cfg_.durationS = (uint32_t)(v * 60), keep(); }, 5, 1440, 5,
                                 Number::Scale::Linear, "min", 0))->showIf(idle);
    add(std::make_unique<Number>("One round every", [this] { return (float)cfg_.intervalS; }, [this](float v) { cfg_.intervalS = (uint32_t)v, keep(); }, 10, 3600, 10,
                                 Number::Scale::Linear, "s", 0))->showIf(idle);
  }
  void enter(Ui &ui) override {
    MenuPage::enter(ui);
    l_ = ui.host().warmLive();
    cfg_ = l_.cfg;
    msg_.clear();
  }
  bool keepAwake() const override { return false; }  // it takes an hour

 protected:
  int header(Canvas &c, const UiLive &, int y) override {
    l_ = ui_.host().warmLive();
    int ry = y + 2;
    auto line = [&](const std::string &name, const std::string &a, const std::string &b, uint16_t colour) {
      c.text(8, ry, name, col::DIM);
      c.text(220, ry, a, colour, Font::Small, Align::Right);
      c.text(312, ry, b, colour, Font::Small, Align::Right);
      ry += 16;
    };
    auto num = [](double v, const char *f = "%+.2f") { return std::isnan(v) ? std::string("--") : fmt(f, (float)v); };
    if (l_.running) {
      msg_.clear();
      const int all = std::max<int>(1, l_.cfg.durationS), at = std::min<int>(all, l_.elapsedS);
      c.text(8, ry, std::to_string(at / 60) + " of " + std::to_string(all / 60) + " min", col::TEXT);
      c.text(312, ry, l_.step < 0 ? std::string("waits") : noteName(l_.key), col::TEXT, Font::Small, Align::Right);
      ry += 18;
      c.rect(8, ry, 304, 6, col::LINE);
      c.fillRect(8, ry, (int)(304LL * at / all), 6, col::ACCENT);
      ry += 12;
    } else {
      c.text(8, ry, l_.armed ? "Armed: switch the power off now" : "The first hour after power on", l_.armed ? col::ACCENT : col::TEXT);
      ry += 17;
    }
    if (l_.have) {
      line("cents", "VCO1", "VCO2", col::DIM);
      line("C4, start", num(l_.first[0]), num(l_.first[1]), col::TEXT);
      line(l_.running ? "C4, now" : "C4, end", num(l_.c4[0]), num(l_.c4[1]), col::TEXT);
      line("Per octave", num(l_.scale[0]), num(l_.scale[1]), col::TEXT);
      line("Corrected, RMS", num(l_.rms[0], "%.2f"), num(l_.rms[1], "%.2f"), col::ACCENT);
    }
    const std::string note = !msg_.empty() ? msg_ : l_.note;
    if (!note.empty()) c.text(8, ry, note.substr(0, 38), note == "Finished" ? col::TEXT : col::WARN), ry += 17;
    c.hline(0, ry + 2, Canvas::W, col::LINE);
    return ry + 5 - y;
  }

 private:
  void keep() {  // armed already? Then the new numbers count too
    if (l_.armed) msg_ = ui_.host().warmArm(true, cfg_);
  }
  Ui &ui_;
  warmup::Live l_;
  warmup::Config cfg_;
  std::string msg_;
};

// v3.64 the three-point test (adaptive.h)
class AdaptivePage : public MenuPage {
 public:
  explicit AdaptivePage(Ui &ui) : MenuPage("Adaptive VCO test"), ui_(ui) {
    auto idle = [this] { return !l_.running; };
    add(std::make_unique<Action>("Arm for next power on", [this](Ui &u) { msg_ = u.host().adaptArm(true, cfg_); }))->showIf([this] { return !l_.running && !l_.armed; });
    add(std::make_unique<Action>("Disarm", [this](Ui &u) { msg_ = u.host().adaptArm(false, cfg_); }))->showIf([this] { return !l_.running && l_.armed; });
    add(std::make_unique<Action>("Start now", [this](Ui &u) { msg_ = u.host().adaptStart(cfg_); }))->showIf(idle);
    add(std::make_unique<Action>("Stop", [](Ui &u) { u.host().octStop(); }))->showIf([this] { return l_.running; });
    add(std::make_unique<Number>("Duration", [this] { return cfg_.durationS / 60.0f; }, [this](float v) { cfg_.durationS = (uint32_t)(v * 60), keep(); }, 5, 1440, 5,
                                 Number::Scale::Linear, "min", 0))->showIf(idle);
    add(std::make_unique<Choice>("88 keys at the end", std::vector<std::string>{"No", "Yes"}, [this] { return (int)cfg_.last88; },
                                 [this](int v) { cfg_.last88 = v, keep(); }))->showIf(idle);
    add(std::make_unique<Choice>("Plays", std::vector<std::string>{"Adaptive", "Predicted", "Predicted after 5", "Predicted after 10", "10 min + C4 at 15", "10 min + C4 at 20", "Predicted after 15", "Predicted after 30"},
                                 [this] {
                                   int i = 0;
                                   while (i < 7 && playsOf(i) != cfg_.predict) i++;
                                   return playsOf(i) == cfg_.predict ? i : 0;
                                 },
                                 [this](int v) { cfg_.predict = playsOf(v), keep(); }))->showIf(idle);
  }
  void enter(Ui &ui) override {
    MenuPage::enter(ui);
    l_ = ui.host().adaptLive();
    cfg_ = l_.cfg;
    msg_.clear();
  }
  bool keepAwake() const override { return false; }  // it takes more than an hour

 protected:
  int header(Canvas &c, const UiLive &, int y) override {
    l_ = ui_.host().adaptLive();
    int ry = y + 2;
    auto line = [&](const std::string &name, const std::string &a, const std::string &b, uint16_t colour) {
      c.text(8, ry, name, col::DIM);
      c.text(220, ry, a, colour, Font::Small, Align::Right);
      c.text(312, ry, b, colour, Font::Small, Align::Right);
      ry += 16;
    };
    auto num = [](float v, const char *f = "%.2f") { return std::isnan(v) ? std::string("--") : fmt(f, v); };
    if (l_.running) {
      msg_.clear();
      const int at = l_.elapsedS, all = std::max<int>(1, at + l_.leftS);
      c.text(8, ry, l_.last ? "All keys, " + std::to_string(l_.step + 1) + " of " + std::to_string(l_.steps) : std::to_string(at / 60) + " of " + std::to_string(all / 60) + " min", col::TEXT);
      const char *WAY[] = {" raw", " current", l_.cfg.predict ? " predicted" : " adaptive"};
      c.text(312, ry, l_.step < 0 ? std::string("waits") : noteName(l_.key) + WAY[l_.way], col::TEXT, Font::Small, Align::Right);
      ry += 18;
      c.rect(8, ry, 304, 6, col::LINE);
      c.fillRect(8, ry, (int)(304LL * at / all), 6, col::ACCENT);
      ry += 12;
    } else {
      c.text(8, ry, l_.armed ? "Armed: switch the power off now" : "Corrects with C2, C4 and C6", l_.armed ? col::ACCENT : col::TEXT);
      ry += 17;
    }
    if (l_.have) {
      line("Error, RMS ct", "VCO1", "VCO2", col::DIM);
      if (!l_.last) line("Raw", num(l_.rms[0][0]), num(l_.rms[1][0]), col::TEXT);
      line("Current", num(l_.rms[0][1]), num(l_.rms[1][1]), col::TEXT);
      line(l_.cfg.predict ? "Predicted" : "Adaptive", num(l_.rms[0][2]), num(l_.rms[1][2]), col::ACCENT);
      line("Per octave", num(l_.scale[0], "%+.2f"), num(l_.scale[1], "%+.2f"), col::TEXT);
    }
    const std::string note = !msg_.empty() ? msg_ : l_.note;
    if (!note.empty()) c.text(8, ry, note.substr(0, 38), note == "Finished" ? col::TEXT : col::WARN), ry += 17;
    c.hline(0, ry + 2, Canvas::W, col::LINE);
    return ry + 5 - y;
  }

 private:
  static uint8_t playsOf(int i) {  // adaptive::Config::predict: 1 + minutes of measuring
    static constexpr uint8_t P[] = {0, 1, 6, 11, adaptive::AGAIN_15, adaptive::AGAIN_20, 16, 31};
    return P[i];
  }
  void keep() {  // armed already? Then the new numbers count too
    if (l_.armed) msg_ = ui_.host().adaptArm(true, cfg_);
  }
  Ui &ui_;
  adaptive::Live l_;
  adaptive::Config cfg_;
  std::string msg_;
};

// ---------------------------------------------------------------- drift hold
class DriftPage : public MenuPage {
 public:
  explicit DriftPage(Ui &ui) : MenuPage("Pitch hold / quantize") {
    // What the V/oct jacks do, here too: otherwise the only way back to Drift hold
    // (or to the sequencer) is through the MIDI page.
    for (int o = 0; o < 2; o++) {
      VoctFunc *f = &ui.settings().voct[o];
      add(std::make_unique<Choice>(o == 0 ? "V/oct A (with L)" : "V/oct B (with R)", names(VOCT_FUNC_NAMES),
                                   [f] { return (int)*f; }, [f](int v) { *f = (VoctFunc)v; }));
    }
    for (int ch = 0; ch < 2; ch++) {
      std::string n = ch == 0 ? "Osc 1 " : "Osc 2 ";
      // The Hold/Free state lives in the drift loop, not in Settings: read it from the live
      // values the page last saw, write it through the host.
      add(std::make_unique<Choice>(n + "mode", std::vector<std::string>{"Free", "Hold", "Quantize"},
                                   [this, ch] { return (int)last_.drift[ch].mode; },
                                   [this, ch, &ui](int v) {
                                     last_.drift[ch].mode = v;
                                     ui.host().driftSetMode(ch, v);
                                   }));
      auto hold = [this, ch] { return last_.drift[ch].mode == 1; };
      auto quant = [this, ch] { return last_.drift[ch].mode == 2; };
      // Quantizer: how much of the way to the note per 50 ms reading, and how close to the note.
      add(std::make_unique<Number>(n + "quant. speed", [this, ch] { return last_.drift[ch].qSpeed * 100; },
                                   [this, ch, &ui](float v) {
                                     UiLive::Drift &d = last_.drift[ch];
                                     d.qSpeed = v / 100;
                                     ui.host().driftSetQuant(ch, d.qSpeed, d.qAmount);
                                   },
                                   1, 100, 1, Number::Scale::Linear, "%", 0))->showIf(quant);
      add(std::make_unique<Number>(n + "quant. amount", [this, ch] { return last_.drift[ch].qAmount * 100; },
                                   [this, ch, &ui](float v) {
                                     UiLive::Drift &d = last_.drift[ch];
                                     d.qAmount = v / 100;
                                     ui.host().driftSetQuant(ch, d.qSpeed, d.qAmount);
                                   },
                                   0, 100, 5, Number::Scale::Linear, "%", 0))->showIf(quant);
      add(std::make_unique<Action>(n + "hold nearest note", [ch](Ui &u) { u.host().driftSnap(ch); },
                                   [this, ch] {
                                     const UiLive::Drift &d = last_.drift[ch];
                                     if (!d.signal || d.hz <= 0) return std::string("");
                                     return noteName((int)std::lround(69 + 12 * std::log2(d.hz / 440.0)));
                                   }))->showIf(hold);
      add(std::make_unique<Action>(n + "hold this exact Hz", [ch](Ui &u) { u.host().driftLock(ch); }, nullptr))
          ->showIf(hold);
      add(std::make_unique<Number>(n + "speed", [this, ch] { return last_.drift[ch].gain * 100; },
                                   [this, ch, &ui](float v) {
                                     last_.drift[ch].gain = v / 100;
                                     ui.host().driftSetGain(ch, v / 100);
                                   },
                                   1, 100, 0.25f, Number::Scale::Log, "%/s", 1))->showIf(hold);
      add(std::make_unique<Action>(n + "reset corr.", [ch](Ui &u) { u.host().driftResetCorr(ch); }, nullptr))
          ->showIf(hold);      add(std::make_unique<Action>(n + "recenter now", [ch](Ui &u) { u.host().voctRecenter(ch); }, nullptr));
      add(std::make_unique<Action>(n + "offset to 0", [ch](Ui &u) { u.host().voctResetOffset(ch); }, nullptr));
    }
    // Which V/oct jack belongs to which audio input. Patch an oscillator's audio into IN L
    // and its V/oct from the jack shown here, or the loop steers the wrong oscillator.
    add(std::make_unique<Choice>("Pairing", std::vector<std::string>{"L>J23 R>J22", "L>J22 R>J23"},
                                 [this] { return last_.voctSwap ? 1 : 0; },
                                 [this, &ui](int v) {
                                   last_.voctSwap = v;
                                   ui.host().setVoctSwap(v == 1);
                                 }));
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
    // One line per oscillator: which jack it drives, the note it is on, the mode.
    for (int ch = 0; ch < 2; ch++) {
      const UiLive::Drift &d = l.drift[ch];
      int ry = y + 2 + ch * 20;
      bool to22 = (ch == 0) == l.voctSwap;  // which jack this loop drives
      c.text(6, ry, std::string(ch == 0 ? "L>" : "R>") + (to22 ? "J22" : "J23"), col::DIM);
      if (d.signal) {
        c.text(70, ry, noteName((int)std::lround(69 + 12 * std::log2(d.hz / 440.0))), col::TEXT);
        if (d.targetHz > 0) c.text(120, ry, fmt("%+.1f ct", d.errCents), col::DIM);
      } else {
        c.text(70, ry, "no signal", col::DIM);
      }
      static const char *M[3] = {"FREE", "HOLD", "QUANT"};
      const char *st = d.noResponse ? "NO RESP" : d.paused ? "TUNING" : M[d.mode < 3 ? d.mode : 0];
      c.text(Canvas::W - 6, ry, st, d.noResponse ? col::BAD : d.mode ? col::GOOD : col::WARN, Font::Small, Align::Right);
    }
    c.hline(0, y + 43, Canvas::W, col::LINE);
    return 46;
  }

 private:
  UiLive last_;
};

// ---------------------------------------------------------------- tuner
// Turn the knob of the oscillator until the meter is in the middle and the box turns green.
//
// v3.68: it only listens, the patch plays on. Or it gives the oscillator a voltage you can trust: "V/oct" chooses the
// jack(s), "Volts" 0 V or whole octaves from it. The meter then shows how far the oscillator is from the note that
// belongs to that voltage. Leaving the page lets go (vref.h).
class TunerPage : public Page {
 public:
  std::string title() const override { return "Tuner"; }
  bool holdsJack() const override { return true; }  // the screen goes off: this page closes
  bool keepAwake() const override { return mask_; }

  void enter(Ui &) override {
    good_[0] = good_[1] = 0;
    field_ = 0;
    edit_ = false;
    said_.clear();
  }
  void leave(Ui &ui) override {
    ui.host().tunerLeds(-1);
    ui.host().refLeave();
    mask_ = 0;
  }
  void turn(int d, Ui &ui) override {
    auto lim = [](int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; };
    said_.clear();
    if (!edit_) {
      field_ = lim(field_ + d, 0, mask_ ? 1 : 2);
    } else if (field_ == 0) {
      pick_ = lim(pick_ + d, 0, 3);  // only counts after the push: turning past A must not move that oscillator
    } else if (field_ == 2) {
      input_ = lim(input_ + d, 0, 1);
      good_[input_] = 0;
    } else if (mask_) {
      const int v = lim(volts_ + d, vref::lowest(ui.host().bipolar()), vref::MAX_V);
      if (v != volts_) set(ui, mask_, v);
    } else {
      target_ = lim(target_ + d, -1, 11);  // -1 = Auto, 0..11 = C..B
      good_[0] = good_[1] = 0;
    }
  }
  void press(Ui &ui) override {
    said_.clear();
    edit_ = !edit_;
    if (field_) return;
    if (edit_) pick_ = mask_;
    else if (pick_ != mask_) set(ui, pick_, mask_ ? volts_ : 0);
  }
  bool back(Ui &) override {  // first out of the field, then out of the page
    const bool was = edit_;
    edit_ = false;
    return was;
  }

  void draw(Canvas &c, const UiLive &l, Ui &ui) override {
    see(ui.host().refState());  // also when the web page or a test changed it
    c.clear(col::BG);
    Ui::titleBar(c, title(), l);

    static const char *OUT[4] = {"Listen", "A", "B", "A + B"};
    const int shown = edit_ && field_ == 0 ? pick_ : mask_;
    chip(c, 0, 8, 132, "V/oct", OUT[shown]);
    chip(c, 1, 146, 92, mask_ ? "Volts" : "Note", mask_ ? volts_ ? fmt("%+.0f", (double)volts_) : std::string("0") : target_ < 0 ? "Auto" : NAMES[target_]);
    if (!mask_) chip(c, 2, 244, 68, "In", input_ ? "R" : "L");

    if (mask_ == 3) {
      both(c, l, ui);
    } else {
      one(c, l, ui, mask_ ? mask_ - 1 : input_);
    }
    const bool warn = !said_.empty();
    const std::string foot = warn ? said_ : mask_ ? "No patch, no MIDI here. Back = let go" : "Only listens: the patch plays on";
    c.text(Canvas::W / 2, 220, foot.substr(0, 39), warn ? col::WARN : col::DIM, Font::Small, Align::Center);
  }

 private:
  static constexpr const char *NAMES[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  struct Heard {
    bool valid = false;
    int note = 60;
    float want = 0, cents = 0;
  };

  void set(Ui &ui, int mask, int volts) {
    said_ = ui.host().refSet(mask, volts);
    see(ui.host().refState());  // at once: the next turn can come before the next picture
  }
  void see(const vref::State &r) {
    if (r.mask == mask_ && r.volts == volts_) return;
    mask_ = r.mask;
    volts_ = r.volts;
    good_[0] = good_[1] = 0;
    if (mask_ && field_ == 2) field_ = 0, edit_ = false;
    if (!mask_ && *r.why) said_ = r.why;
  }

  void chip(Canvas &c, int f, int x, int w, const char *name, const std::string &value) {
    const bool here = f == field_;
    if (here && edit_) c.fillRect(x, 30, w, 24, col::ACCENT);
    else c.rect(x, 30, w, 24, here ? col::ACCENT : col::LINE);
    c.text(x + 6, 34, name, here && edit_ ? col::BG : col::DIM);
    c.text(x + w - 6, 34, value, here && edit_ ? col::BG : col::TEXT, Font::Small, Align::Right);
  }

  // The note it should be, and how far the oscillator on input o is from it
  Heard hear(const UiLive &l, Ui &ui, int o) {
    const UiLive::Input &in = l.in[o];
    Heard h;
    h.valid = in.valid && in.hz > 0;
    const double midi = h.valid ? 69.0 + 12.0 * std::log2(in.hz / 440.0) : 60;
    if (mask_ >> o & 1) h.note = vref::noteAt(ui.host().refZero(o), volts_);
    else if (target_ < 0) h.note = (int)std::lround(midi);
    else h.note = target_ + 12 * (int)std::lround((midi - target_) / 12.0);  // in the octave we hear
    h.want = vref::hzOf(h.note);
    if (h.valid) h.cents = vref::centsOff(in.hz, h.want);
    // Count good readings in a row (a new one arrives every 0.25 s)
    if (!h.valid) good_[o] = 0;
    else if (in.seq != lastSeq_[o]) good_[o] = std::fabs(h.cents) < 3 ? good_[o] + 1 : 0;
    lastSeq_[o] = in.seq;
    return h;
  }
  bool inTune(int o) const { return good_[o] >= 3; }  // 3 readings in a row within 3 cents (~0.75 s)
  static uint16_t colour(float ct) { return std::fabs(ct) < 3 ? col::GOOD : std::fabs(ct) < 15 ? col::WARN : col::BAD; }
  static std::string off(float ct) {  // far off: in semitones, or the number doesn't say much
    return std::fabs(ct) < 1000 ? fmt("%+.1f ct", (double)ct) : fmt("%+.1f semitones", ct / 100.0);
  }

  static void meter(Canvas &c, int y, int h, const Heard &e) {  // -50 .. +50 cents
    const int x = 20, w = Canvas::W - 40, mid = x + w / 2;
    c.fillRect(x, y, w, h, col::PANEL);
    c.fillRect(mid - w * 3 / 100, y, w * 6 / 100 + 1, h, col::INK ? rgb(198, 216, 186) : rgb(20, 70, 40));  // the +-3 cents zone
    for (int t : {-50, -25, -10, 0, 10, 25, 50}) c.vline(mid + t * w / 100, y + h, t == 0 ? 8 : 5, col::DIM);
    if (!e.valid) return;
    const float ct = e.cents < -50 ? -50 : e.cents > 50 ? 50 : e.cents;
    c.fillRect(mid + (int)(ct * w / 100) - 2, y - 4, 5, h + 8, colour(e.cents));
  }

  std::string volts(int o) const { return mask_ >> o & 1 ? fmt(volts_ ? "%+.3f V" : "%.3f V", (double)volts_) : std::string("the patch"); }

  void one(Canvas &c, const UiLive &l, Ui &ui, int o) {
    const Heard h = hear(l, ui, o);
    const bool forced = mask_ >> o & 1;
    c.text(20, 66, h.valid || forced ? noteName(h.note) : "--", col::ACCENT, Font::Big);
    const int x = 118, x2 = 304;
    c.text(x, 62, "V/oct gives", col::DIM);
    c.text(x2, 62, volts(o), col::TEXT, Font::Small, Align::Right);
    c.text(x, 80, "Expected", col::DIM);
    c.text(x2, 80, h.valid || forced ? fmt("%.2f Hz", (double)h.want) : "--", col::TEXT, Font::Small, Align::Right);
    c.text(x, 98, o ? "Heard, IN R" : "Heard, IN L", col::DIM);
    c.text(x2, 98, h.valid ? fmt("%.2f Hz", (double)l.in[o].hz) : "no signal", h.valid ? col::TEXT : col::WARN, Font::Small, Align::Right);
    meter(c, 126, 24, h);

    const int by = 170, bh = 42;
    if (h.valid && inTune(o)) {
      c.fillRect(20, by, Canvas::W - 40, bh, col::GOOD);
      c.text(Canvas::W / 2, by + 3, "IN TUNE", col::INK, Font::Big, Align::Center);
    } else if (h.valid) {
      c.rect(20, by, Canvas::W - 40, bh, colour(h.cents));
      c.text(Canvas::W / 2, by + 13, off(h.cents) + (h.cents < 0 ? "  tune UP" : "  tune DOWN"), colour(h.cents), Font::Small, Align::Center);
    }
    // The 8 LEDs show the same: middle two = in tune, left = flat, right = sharp
    int leds = 0;
    if (h.valid && inTune(o)) leds = 0x18;
    else if (h.valid) {
      const int k = (int)std::lround(3.5 + h.cents / 10.0);
      leds = 1 << (k < 0 ? 0 : k > 7 ? 7 : k);
    }
    ui.host().tunerLeds(leds);
  }

  void both(Canvas &c, const UiLive &l, Ui &ui) {
    int leds = 0;
    for (int o = 0; o < 2; o++) {
      const Heard h = hear(l, ui, o);
      const int y = 62 + 78 * o;
      c.text(20, y, (o ? "B  " : "A  ") + noteName(h.note) + "  " + volts(o), col::ACCENT);
      c.text(304, y, fmt("expected %.2f", (double)h.want), col::DIM, Font::Small, Align::Right);
      const bool ok = h.valid && inTune(o);
      c.text(20, y + 18, h.valid ? fmt("%.2f Hz", (double)l.in[o].hz) : std::string(o ? "no signal on IN R" : "no signal on IN L"), h.valid ? col::TEXT : col::WARN);
      if (h.valid) c.text(304, y + 18, ok ? "IN TUNE" : off(h.cents) + (h.cents < 0 ? " UP" : " DOWN"), ok ? col::GOOD : colour(h.cents), Font::Small, Align::Right);
      meter(c, y + 42, 12, h);
      // Four LEDs each: the middle two = in tune, the outer ones = flat or sharp
      if (h.valid) leds |= (ok ? 6 : h.cents < 0 ? 1 : 8) << (4 * o);
    }
    ui.host().tunerLeds(leds);
  }

  int field_ = 0;  // 0 = V/oct, 1 = volts or note, 2 = input
  bool edit_ = false;
  int pick_ = 0;   // the choice before the push
  int mask_ = 0, volts_ = 0;  // what is on, as last seen
  int input_ = 0;   // 0 = IN L (J26), 1 = IN R (J28)
  int target_ = 0;  // C
  int good_[2] = {0, 0};
  uint32_t lastSeq_[2] = {0, 0};
  std::string said_;
};
constexpr const char *TunerPage::NAMES[12];

// ---------------------------------------------------------------- screen + WiFi
class ScreenPage : public MenuPage {
 public:
  explicit ScreenPage(Ui &ui) : MenuPage("Screen") {
    ScreenCfg *sc = &ui.settings().screen;
    add(std::make_unique<Number>("Brightness", [sc] { return (float)sc->brightness; },
                                 [sc](float v) { sc->brightness = (uint8_t)v; }, 10, 100, 10, Number::Scale::Linear,
                                 "%", 0));
    Settings *s = &ui.settings();
    add(std::make_unique<Choice>("Colours", std::vector<std::string>{"Dark", "Light"}, [s] { return (int)s->light; },
                                 [s](int v) { s->light = (uint8_t)v; }));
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

// ---------------------------------------------------------------- QR code: open the web page with a phone
// Shows a QR code of http://<ip>/patch. While the setup hotspot is open, a push switches to a
// second code that JOINS the hotspot (phones understand "WIFI:T:WPA;S:<name>;P:<password>;;").
class QrPage : public Page {
 public:
  std::string title() const override { return "Phone / web page"; }
  void press(Ui &) override { join_ = !join_; }
  void enter(Ui &) override { join_ = false; }
  void draw(Canvas &c, const UiLive &l, Ui &ui) override {
    c.clear(col::BG);
    Ui::titleBar(c, title(), l);
    bool on = l.wifi == UiLive::Wifi::Connected;
    std::string text, line1, line2, line3;
    if (l.hotspot && (join_ || !on)) {
      if (join_) {
        text = "WIFI:T:WPA;S:SynthPatch-Setup;P:synthpatch;;";
        line1 = "1. join the hotspot";
        line2 = "SynthPatch-Setup";
        line3 = "pw synthpatch";
      } else {
        text = "http://192.168.4.1/wifi";
        line1 = "2. then open";
        line2 = "192.168.4.1/wifi";
        line3 = "push = join code";
      }
    } else if (on) {
      text = "http://" + l.ip + "/patch";
      line1 = "scan to open";
      line2 = l.ip;
      line3 = l.ssid;
    } else {
      c.text(Canvas::W / 2, 110, l.wifi == UiLive::Wifi::Off ? "WiFi is off (Menu > System)" : "connecting...", col::DIM,
             Font::Small, Align::Center);
      return;
    }
    if (text != cachedText_) {  // only calculate a new code when the text changed
      cachedText_ = text;
      if (!ui.host().qr(text, mods_, size_)) size_ = 0;
    }
    const int top = Ui::TITLE_H + 6, avail = Canvas::H - top - 6;
    if (size_ > 0) {
      int sc = std::min(avail, 170) / (size_ + 4);  // + quiet zone of 2 modules each side; room for text
      int w = sc * (size_ + 4);
      c.fillRect(6, top, w, w, rgb(255, 255, 255));  // always white, or a phone cannot read it
      for (int y = 0; y < size_; y++)
        for (int x = 0; x < size_; x++)
          if (mods_[y * size_ + x]) c.fillRect(6 + (x + 2) * sc, top + (y + 2) * sc, sc, sc, rgb(0, 0, 0));
      int tx = 6 + w + 10;
      c.text(tx, top + 10, line1, col::DIM);
      c.text(tx, top + 32, line2, col::TEXT);
      c.text(tx, top + 54, line3, col::DIM);
      if (l.hotspot && on) c.text(tx, top + 90, "push: hotspot", col::DIM);
    }
  }

 private:
  bool join_ = false;
  std::string cachedText_;
  std::vector<uint8_t> mods_;
  int size_ = 0;
};

// ---------------------------------------------------------------- typing text with the encoder
// Turn = pick a character, push = type it, hold = done, back = delete the last character
// (back on an empty line = cancel).
class TextEntryPage : public Page {
 public:
  using Done = std::function<void(Ui &, const std::string &)>;
  void start(std::string title, std::string text, Done done, bool allowEmpty = true) {
    title_ = std::move(title);
    text_ = std::move(text);
    done_ = std::move(done);
    allowEmpty_ = allowEmpty;
    sel_ = 2;
  }
  std::string title() const override { return title_; }
  void turn(int d, Ui &) override {
    int n = (int)chars().size() + 2;
    sel_ = ((sel_ + d) % n + n) % n;
  }
  void press(Ui &ui) override {
    if (sel_ == 0) return finish(ui);
    if (sel_ == 1) {
      if (!text_.empty()) text_.pop_back();
      return;
    }
    if (text_.size() < 63) text_ += chars()[sel_ - 2];
  }
  bool longPress(Ui &ui) override {
    finish(ui);
    return true;
  }
  bool back(Ui &ui) override {
    if (text_.empty()) return false;  // cancel: the page closes
    text_.pop_back();
    (void)ui;
    return true;
  }
  void draw(Canvas &c, const UiLive &l, Ui &) override {
    c.clear(col::BG);
    Ui::titleBar(c, title_, l);
    // the text so far, with a cursor; the end is shown when it is longer than the screen
    std::string t = text_ + "_";
    if (t.size() > 36) t = "<" + t.substr(t.size() - 35);
    c.fillRect(6, 40, Canvas::W - 12, 26, col::PANEL);
    c.text(12, 45, t, col::TEXT);
    // the character wheel: 9 entries, the selected one in the middle, big
    const int n = (int)chars().size() + 2, cx = Canvas::W / 2;
    for (int k = -4; k <= 4; k++) {
      int i = ((sel_ + k) % n + n) % n;
      std::string s = i == 0 ? "OK" : i == 1 ? "DEL" : std::string(1, chars()[i - 2] == ' ' ? '_' : chars()[i - 2]);
      if (i >= 2 && chars()[i - 2] == ' ') s = "space";
      bool me = k == 0;
      int x = cx + k * 34;
      if (me) {
        c.fillRect(x - 24, 82, 48, 50, col::ACCENT);
        c.text(x, 88, s.size() > 1 ? s.substr(0, 3) : s, col::INK, s.size() > 1 ? Font::Small : Font::Big, Align::Center);
      } else {
        c.text(x, 98, s.size() > 1 ? s.substr(0, 3) : s, i < 2 ? col::ACCENT : col::DIM, Font::Small, Align::Center);
      }
    }
    c.text(6, 150, "turn: pick   push: type", col::DIM);
    c.text(6, 168, "hold: done   back: delete", col::DIM);
    c.text(6, 194, std::to_string(text_.size()) + " characters", col::DIM);
  }

 private:
  static const std::string &chars() {
    static const std::string s =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 !@#$%&*-_.+=?/:;,()[]{}<>'\"~^|`\\";
    return s;
  }
  void finish(Ui &ui) {
    if (text_.empty() && !allowEmpty_) return;
    Done d = done_;
    std::string t = text_;
    ui.pop();
    if (d) d(ui, t);
  }
  std::string title_, text_;
  Done done_;
  bool allowEmpty_ = true;
  int sel_ = 2;
};
static TextEntryPage *gText = nullptr;  // one shared text page (made in Ui::build)

// ---------------------------------------------------------------- WiFi network lists
// A simple list page whose entries change (saved networks, scan results).
class ListPage : public Page {
 public:
  void turn(int d, Ui &) override {
    int n = count();
    if (n) sel_ = std::min(n - 1, std::max(0, sel_ + d));
    confirm_ = -1;
  }
  void draw(Canvas &c, const UiLive &l, Ui &ui) override {
    c.clear(col::BG);
    Ui::titleBar(c, title(), l);
    refresh(ui);
    int n = count(), y0 = Ui::TITLE_H + 4, rows = 8;
    if (sel_ >= n) sel_ = n ? n - 1 : 0;
    int top = std::max(0, std::min(sel_ - rows / 2, n - rows));
    for (int k = 0; k < rows && top + k < n; k++) {
      int i = top + k, y = y0 + k * 22;
      if (i == sel_) c.fillRect(0, y, Canvas::W, 22, col::PANEL);
      c.text(10, y + 3, label(i), i == sel_ ? col::ACCENT : col::TEXT);
      c.text(Canvas::W - 10, y + 3, value(i), col::DIM, Font::Small, Align::Right);
    }
    std::string f = footer();
    if (confirm_ >= 0) f = "push again = forget, turn = keep";
    if (!f.empty()) c.text(10, Canvas::H - 20, f, confirm_ >= 0 ? col::WARN : col::DIM);
  }

 protected:
  virtual void refresh(Ui &) {}
  virtual int count() const = 0;
  virtual std::string label(int i) const = 0;
  virtual std::string value(int) const { return ""; }
  virtual std::string footer() const { return ""; }
  int sel_ = 0, confirm_ = -1;
};

class ScanPage : public ListPage {
 public:
  std::string title() const override { return "Add network"; }
  void enter(Ui &ui) override {
    ui.host().wifiScan();
    sel_ = 0;
  }
  void press(Ui &ui) override {
    if (sel_ >= (int)nets_.size()) {  // "other": type the name first
      gText->start("Network name", "", [](Ui &u, const std::string &name) { askPass(u, name); }, false);
      ui.push(gText);
      return;
    }
    askPass(ui, nets_[sel_].first);
  }

 protected:
  static void askPass(Ui &ui, const std::string &ssid) {
    gText->start("Password for " + ssid.substr(0, 16), "", [ssid](Ui &u, const std::string &pw) {
      u.host().wifiAdd(ssid, pw);
      u.pop();  // back to the WiFi page, which shows the status
    });
    ui.push(gText);
  }
  void refresh(Ui &ui) override { done_ = ui.host().wifiScanResults(nets_); }
  int count() const override { return (int)nets_.size() + 1; }
  std::string label(int i) const override {
    return i < (int)nets_.size() ? nets_[i].first.substr(0, 26) : std::string("other (type the name)");
  }
  std::string value(int i) const override { return i < (int)nets_.size() ? std::to_string(nets_[i].second) + " dBm" : ""; }
  std::string footer() const override { return done_ ? "push = enter the password" : "scanning..."; }
  std::vector<std::pair<std::string, int>> nets_;
  bool done_ = false;
};

class SavedPage : public ListPage {
 public:
  explicit SavedPage(Page *scan) : scan_(scan) {}
  std::string title() const override { return "Saved networks"; }
  void enter(Ui &) override { confirm_ = -1; }
  void press(Ui &ui) override {
    if (sel_ >= (int)nets_.size()) {
      ui.push(scan_);
      return;
    }
    if (confirm_ == sel_) {
      ui.host().wifiForget(nets_[sel_]);
      confirm_ = -1;
    } else {
      confirm_ = sel_;
    }
  }

 protected:
  void refresh(Ui &ui) override { nets_ = ui.host().wifiSaved(); }
  int count() const override { return (int)nets_.size() + 1; }
  std::string label(int i) const override { return i < (int)nets_.size() ? nets_[i].substr(0, 28) : std::string("+ add network"); }
  std::string footer() const override { return "push a network = forget it"; }
  std::vector<std::string> nets_;
  Page *scan_;
};

// ---------------------------------------------------------------- v3.20 patches
// v3.41: the cables of one patching style (presets.h), to plug them in with the module in front of you.
class StylePage : public ListPage {
 public:
  void setStyle(const presets::Style *s) {
    s_ = s;
    sel_ = 0;
  }
  std::string title() const override { return s_ ? s_->name : ""; }
  void press(Ui &ui) override { ui.pop(); }

 protected:
  int count() const override {
    int n = 0;
    if (s_)
      for (const auto &c : s_->cables) n += c.jack != nullptr;
    return n;
  }
  std::string label(int i) const override { return s_->cables[i].jack; }
  std::string value(int i) const override { return s_->cables[i].to; }
  const presets::Style *s_ = nullptr;
};

// Every saved patch, then the presets with their category. Push = load it (the web task reads
// the file and applies it a moment later). The one playing now has a dot in front.
class PatchesPage : public ListPage {
 public:
  explicit PatchesPage(StylePage *cables) : cables_(cables) {}
  std::string title() const override { return title_.empty() ? "Patches" : title_; }
  // Show only one group (the patch bank uses this). all() = no filter.
  using Filter = std::function<bool(const UiHost::PatchEntry &)>;
  void setGroup(const std::string &title, Filter f, const presets::Style *style = nullptr) {
    title_ = title;
    filter_ = std::move(f);
    style_ = style;
    sel_ = 0;
  }
  void enter(Ui &ui) override {
    load(ui);
    const std::string a = plain(ui.host().patchActive());
    for (int i = 0; i < (int)list_.size(); i++)
      if (list_[i].name == a) sel_ = i + first();  // start on the patch that plays now
    msg_.clear();
  }
  void press(Ui &ui) override {
    if (onCables()) {
      cables_->setStyle(style_);
      return ui.push(cables_);
    }
    if (!valid()) return;
    const auto &e = list_[sel_ - first()];
    ui.host().patchLoad(e);
    ui.showOutput(0, e.name.substr(0, 26));  // v3.43: straight to CV 1
  }
  // v3.22: hold the encoder = put this patch in the patch list, or take it out. The Next /
  // Previous patch buttons follow that list (all patches while it is empty).
  bool longPress(Ui &ui) override {
    if (!valid()) return true;
    UiHost::PatchEntry e = list_[sel_ - first()];
    ui.host().patchToggleInList(e);
    load(ui);
    for (int i = 0; i < (int)list_.size(); i++)  // it moved: keep the cursor on it
      if (list_[i].name == e.name && list_[i].preset == e.preset) sel_ = i + first();
    msg_ = e.slot >= 0 ? "taken out of the list" : "added to the list";
    return true;
  }
  void turn(int d, Ui &ui) override {
    msg_.clear();
    ListPage::turn(d, ui);
  }

 protected:
  // " *" at the end of the active name = changed since it was loaded
  static std::string plain(std::string a) {
    if (a.size() > 2 && a.compare(a.size() - 2, 2, " *") == 0) a.resize(a.size() - 2);
    return a;
  }
  int first() const { return style_ ? 1 : 0; }  // a style starts with the line "Which cables"
  bool onCables() const { return style_ && sel_ == 0; }
  bool valid() const { return sel_ >= first() && sel_ < count(); }
  void refresh(Ui &ui) override { active_ = plain(ui.host().patchActive()); }
  int count() const override { return (int)list_.size() + first(); }
  std::string label(int i) const override {
    if (i < first()) return "  Which cables";
    const auto &e = list_[i - first()];
    std::string nr = e.slot >= 0 ? std::to_string(e.slot + 1) + " " : "";
    return (e.name == active_ ? "* " : "  ") + nr + e.name.substr(0, 20);
  }
  std::string value(int i) const override {
    if (i < first()) return ">";
    return filter_ && !style_ ? std::string() : list_[i - first()].cat;
  }
  std::string footer() const override {
    if (!msg_.empty()) return msg_;
    if (list_.empty()) return "no patches here yet";
    return onCables() ? "push = open" : "push = load, hold = in / out list";
  }
  void load(Ui &ui) {  // the patch list first (1, 2, 3 ...), then the rest
    list_.clear();
    for (auto &e : ui.host().patchList())
      if (!filter_ || filter_(e)) list_.push_back(e);
    std::stable_sort(list_.begin(), list_.end(), [](const UiHost::PatchEntry &x, const UiHost::PatchEntry &y) {
      int a = x.slot < 0 ? 1000 : x.slot, b = y.slot < 0 ? 1000 : y.slot;
      return a < b;
    });
  }
  std::vector<UiHost::PatchEntry> list_;
  std::string active_, msg_, title_;
  Filter filter_;
  const presets::Style *style_ = nullptr;
  StylePage *cables_;
};

// v3.43: save the patch that plays, on the module itself. The lines depend on where it came from:
// one of your own patches can be saved over, a built-in patch only under a new name.
class SavePage : public ListPage {
 public:
  std::string title() const override { return "Save patch"; }
  void enter(Ui &ui) override {
    load(ui);
    ask_.clear();
    asked_ = false;
    sel_ = 0;
  }
  void turn(int d, Ui &ui) override {
    asked_ = false;
    ListPage::turn(d, ui);
  }
  void press(Ui &ui) override {
    if (!ask_.empty()) {  // that name exists already
      if (sel_ == 0) save(ui, ask_);
      ask_.clear();
      sel_ = 0;
      return;
    }
    if (sel_ == 0 && !own_.empty()) return save(ui, own_);
    gText->start("Name of the patch", newName(), [this](Ui &u, const std::string &typed) {
      const std::string n = patchio::cleanName(typed);
      if (n.empty()) return;
      if (!mine(n)) return save(u, n);
      ask_ = n;  // ask first
      sel_ = 1;  // the cursor starts on "No"
    }, false);
    ui.push(gText);
  }

 protected:
  void refresh(Ui &ui) override { state_ = ui.host().patchSaveState(); }
  int count() const override { return !ask_.empty() || !own_.empty() ? 2 : 1; }
  std::string label(int i) const override {
    if (!ask_.empty()) return i ? "No, keep it" : "Replace " + ask_;
    return i == 0 && !own_.empty() ? "Save " + own_ : "Save as new patch";
  }
  std::string footer() const override {
    if (!ask_.empty()) return "this name exists already";
    if (!asked_) return "";
    return state_ == UiHost::SaveState::Failed ? "could NOT save it (card full?)"
           : state_ == UiHost::SaveState::Done ? "saved: " + last_ : "saving...";
  }
  void save(Ui &ui, const std::string &name) {
    ui.host().patchSave(name);
    asked_ = true;
    last_ = own_ = name;
    if (!mine(name)) names_.push_back(name);
    sel_ = 0;
  }
  void load(Ui &ui) {  // names_: your own patches first, then the built-in ones
    std::string a = ui.host().patchActive();
    if (a.size() > 2 && a.compare(a.size() - 2, 2, " *") == 0) a.resize(a.size() - 2);
    names_.clear();
    builtIn_.clear();
    for (const auto &e : ui.host().patchList()) (e.preset ? builtIn_ : names_).push_back(e.name);
    own_ = mine(a) ? a : "";
    base_ = a.empty() ? "My patch" : a;
  }
  static bool in(const std::vector<std::string> &v, const std::string &n) { return std::find(v.begin(), v.end(), n) != v.end(); }
  bool mine(const std::string &n) const { return in(names_, n); }
  // "Round Bass" -> "Round Bass 2", "Round Bass 2" -> "Round Bass 3": the first free number
  std::string newName() const {
    std::string b = own_.empty() ? base_ : own_;
    const size_t sp = b.find_last_of(' ');
    if (sp != std::string::npos && sp + 1 < b.size() && b.find_first_not_of("0123456789", sp + 1) == std::string::npos) b.resize(sp);
    b = b.substr(0, 20);  // a name has 24 characters at most
    for (int n = 2; n < 1000; n++) {
      const std::string t = b + " " + std::to_string(n);
      if (!mine(t) && !in(builtIn_, t)) return t;
    }
    return b;
  }
  std::vector<std::string> names_, builtIn_;
  std::string own_, base_, ask_, last_;
  bool asked_ = false;
  UiHost::SaveState state_ = UiHost::SaveState::None;
};

// v3.29: the patch bank, the last page of the home screen. Push a group = what is in there.
// v3.41: the first line chooses the groups: by type (your saved ones on top) or by patching style.
class BankPage : public ListPage {
 public:
  explicit BankPage(PatchesPage *patches) : patches_(patches) {}
  std::string title() const override { return "Patch bank"; }
  void enter(Ui &ui) override { fill(ui); }
  void press(Ui &ui) override {
    if (sel_ == 0) {
      byStyle_ = !byStyle_;
      return fill(ui);
    }
    const Row &r = rows_[sel_ - 1];
    const std::string name = r.key;
    if (byStyle_) patches_->setGroup(r.label, [name](const UiHost::PatchEntry &e) { return e.style == name; }, r.style);
    else patches_->setGroup(r.label, [name](const UiHost::PatchEntry &e) { return e.cat == name; });
    ui.push(patches_);
  }

 protected:
  struct Row {
    std::string label, key;
    const presets::Style *style;
    int n;  // how many patches are in it
  };
  void fill(Ui &ui) {
    rows_.clear();
    if (byStyle_) {
      for (const auto &s : presets::STYLES) rows_.push_back({s.name, s.name, &s, 0});
      rows_.push_back({"No fixed cables", "", nullptr, 0});
    } else {
      rows_.push_back({"Saved", "Saved", nullptr, 0});
      for (const char *c : presets::CATEGORIES) rows_.push_back({c, c, nullptr, 0});
    }
    for (const auto &e : ui.host().patchList())
      for (auto &r : rows_) r.n += (byStyle_ ? e.style : e.cat) == r.key;
    // Types without a patch are left out; an empty style still shows its cables
    if (!byStyle_)
      rows_.erase(std::remove_if(rows_.begin() + 1, rows_.end(), [](const Row &r) { return !r.n; }), rows_.end());
  }
  int count() const override { return (int)rows_.size() + 1; }
  std::string label(int i) const override { return i ? rows_[i - 1].label : "Sorted by"; }
  std::string value(int i) const override { return i ? std::to_string(rows_[i - 1].n) : byStyle_ ? "patching style" : "type"; }
  std::string footer() const override { return sel_ ? "" : "push = sort the other way"; }
  std::vector<Row> rows_;
  bool byStyle_ = false;
  PatchesPage *patches_;
};

// v3.20: what the 8 buttons under the CV jacks do; v3.23: the same list for the 8 gate inputs
class ControlsPage : public MenuPage {
 public:
  ControlsPage(const std::string &title, const std::string &one, ButtonCfg *cfg) : MenuPage(title) {
    for (int b = 0; b < NUM_OUT; b++) {
      ButtonCfg *c = &cfg[b];
      add(std::make_unique<Choice>(one + " " + std::to_string(b + 1), names(BTN_FUNC_NAMES),
                                   [c] { return (int)c->func; }, [c](int v) { c->func = (BtnFunc)v; }));
      add(std::make_unique<Number>("  interval", [c] { return (float)c->semis; }, [c](float v) { c->semis = (int8_t)v; },
                                   -24, 24, 1, Number::Scale::Linear, "st", 0))
          ->showIf([c] { return c->func == BtnFunc::Transpose || c->func == BtnFunc::TransposeLatch; });
    }
  }
};

class WifiPage : public MenuPage {
 public:
  WifiPage(Ui &ui, Page *saved, Page *scan, Page *qr) : MenuPage("WiFi") {
    WifiMode *w = &ui.settings().wifi;
    add(std::make_unique<Choice>("WiFi", names(WIFI_MODE_NAMES), [w] { return (int)*w; },
                                 [w](int v) { *w = (WifiMode)v; }));
    add(std::make_unique<Link>("QR code for the web page", qr));
    add(std::make_unique<Link>("Add network", scan));
    add(std::make_unique<Link>("Saved networks", saved));
  }

 protected:
  int header(Canvas &c, const UiLive &l, int y) override {
    if (l.wifi == UiLive::Wifi::Connected) {
      c.text(6, y + 2, "On " + l.ssid.substr(0, 24), col::GOOD);
      c.text(6, y + 18, l.ip + "   " + std::to_string(l.rssi) + " dBm", col::DIM);
    } else {
      c.text(6, y + 2, l.wifi == UiLive::Wifi::Off ? "WiFi off (the log keeps recording)" : "Looking for a known network", col::TEXT);
    }
    if (l.hotspot) {
      c.text(6, y + 36, "Hotspot open: SynthPatch-Setup", col::WARN);
      c.text(6, y + 52, "pw synthpatch, 192.168.4.1/wifi", col::DIM);
    } else if (!l.netInfo.empty()) {
      c.text(6, y + 36, l.netInfo, col::DIM);  // gateway, channel, router MAC end: to compare with the router
      c.text(6, y + 52, l.netDiag, col::DIM);  // drops, last reason, begins, free RAM
      c.text(6, y + 68, l.netDiag2, col::DIM);  // web loop rate + engine time
      c.text(6, y + 84, l.netDiag3, col::DIM);  // engine time per part: panel midi clock trig cables out jacks voct leds
      c.text(6, y + 100, l.netDiag4, col::DIM);  // slowest web request + last request
      c.hline(0, y + 120, Canvas::W, col::LINE);
      return 123;
    } else {
      c.text(6, y + 36, "No known network in range: the module", col::DIM);
      c.text(6, y + 52, "opens hotspot SynthPatch-Setup.", col::DIM);
    }
    c.hline(0, y + 72, Canvas::W, col::LINE);
    return 75;
  }
};

// ---------------------------------------------------------------- Prepare for shutdown (v3.69)
// The module remembers how warm it was and when, every few minutes. This does it now, so after the next power on it
// knows how long the oscillators really had to cool down.
class ShutdownPage : public MenuPage {
 public:
  explicit ShutdownPage(Ui &ui) : MenuPage("Shutdown"), host_(ui.host()) {
    add(std::make_unique<Action>("Prepare for shutdown", [this](Ui &) { why_ = host_.prepareOff(); }));
  }
  void enter(Ui &ui) override {
    why_.clear();
    MenuPage::enter(ui);
  }

 protected:
  int header(Canvas &c, const UiLive &, int y) override {
    if (const int left = host_.shutdownS()) {
      c.text(6, y + 2, "Saved. Switch the power off now", col::GOOD);
      c.text(6, y + 20, "(" + std::to_string(left) + " s left)", col::TEXT);
    } else if (!why_.empty()) {
      c.text(6, y + 2, why_, col::BAD);
    } else {
      c.text(6, y + 2, "Saves the log, the temperature", col::DIM);
      c.text(6, y + 20, "and the time before you unplug.", col::DIM);
    }
    c.hline(0, y + 40, Canvas::W, col::LINE);
    return 43;
  }

 private:
  UiHost &host_;
  std::string why_;
};

// ---------------------------------------------------------------- Bluetooth (v3.50)
class BluetoothPage : public MenuPage {
 public:
  explicit BluetoothPage(Ui &ui) : MenuPage("Bluetooth"), host_(ui.host()) {
    add(std::make_unique<Choice>("Bluetooth", std::vector<std::string>{"Off", "On"}, [this] { return (int)want_; },
                                 [this](int v) {
                                   want_ = v;
                                   host_.setBtWanted(want_);
                                 }));
    add(std::make_unique<Action>("Restart to use it", [](Ui &u) { u.host().restartModule(); }))
        ->showIf([this] { return want_ != host_.btEnabled(); });
  }
  void enter(Ui &ui) override {
    want_ = host_.btWanted();  // read once: it comes from the flash, and draw() runs many times a second
    if (host_.btEnabled()) code_ = host_.btCode();
    MenuPage::enter(ui);
  }

 protected:
  int header(Canvas &c, const UiLive &, int y) override {
    if (host_.btEnabled()) {
      c.text(6, y + 2, host_.btState(), col::TEXT);
      c.text(6, y + 20, "Code for the app: " + code_, col::GOOD);
    } else {
      c.text(6, y + 2, "For the app on your phone.", col::TEXT);
      c.text(6, y + 20, "Now: " + host_.btState(), col::DIM);
    }
    c.text(6, y + 38, "WiFi answers slower while it is on.", col::DIM);
    c.hline(0, y + 58, Canvas::W, col::LINE);
    return 61;
  }

 private:
  UiHost &host_;
  bool want_ = false;
  std::string code_;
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
    row("climate", l.shtOk ? fmt("%.2f C, ", l.tempC) + fmt("%.1f %%RH", l.rh) : std::string("no sensor"));
    row("audio in", std::to_string(l.audioFps) + " /s, lost " + std::to_string(l.audioLost));  // should be 48000 and 0
    row("WiFi", l.wifi == UiLive::Wifi::Connected ? l.ip : std::string("not connected"));
    row("CV load", std::to_string(l.load) + " %, slowest " + std::to_string(l.tickUs) + " us");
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
  panel_ = make(std::make_unique<PanelPage>());
  for (int i = 0; i < NUM_MODULES; i++) outPages_[i] = make(std::make_unique<OutputPage>(*this, i));
  Page *midi = make(std::make_unique<MidiPage>(*this, make(std::make_unique<MidiOutsPage>(*this))));
  midi_ = midi;
  Page *clock = make(std::make_unique<ClockPage>(*this));
  seq_ = make(std::make_unique<SeqPage>(*this));
  drums_ = make(std::make_unique<DrumPage>(*this, make));
  tuner_ = make(std::make_unique<TunerPage>());
  Page *drift = make(std::make_unique<DriftPage>(*this));
  drift_ = drift;
  Page *screen = make(std::make_unique<ScreenPage>(*this));
  gText = static_cast<TextEntryPage *>(make(std::make_unique<TextEntryPage>()));
  Page *qr = make(std::make_unique<QrPage>());
  Page *scan = make(std::make_unique<ScanPage>());
  Page *saved = make(std::make_unique<SavedPage>(scan));
  Page *wifi = make(std::make_unique<WifiPage>(*this, saved, scan, qr));
  Page *info = make(std::make_unique<InfoPage>());

  // v3.36: the main menu fits on one screen, the rest sits in five folders. A folder is an
  // ordinary MenuPage; folder() adds the line that opens it and returns it to be filled.
  auto main = std::make_unique<MenuPage>("Menu");
  auto folder = [&make](MenuPage &in, const char *name) -> MenuPage & {
    auto page = std::make_unique<MenuPage>(name);
    MenuPage &ref = *page;
    in.add(std::make_unique<Link>(name, make(std::move(page))));
    return ref;
  };
  main->add(std::make_unique<RunItem>(*this));
  auto cablesPage = std::make_unique<StylePage>();
  StylePage *cables = cablesPage.get();
  make(std::move(cablesPage));
  main->add(std::make_unique<Link>("Patches", make(std::make_unique<PatchesPage>(cables)), [this] {
    std::string a = host_.patchActive();
    return a.empty() ? std::string(">") : a.substr(0, 16);
  }));
  save_ = make(std::make_unique<SavePage>());
  main->add(std::make_unique<Link>("Save patch", save_));

  MenuPage &seqs = folder(*main, "Sequencers");
  record_ = make(std::make_unique<RecordPage>(*this));
  seqs.add(std::make_unique<Link>("Record MIDI", record_));
  seqs.add(std::make_unique<Link>("Sequencer 1", seq_));
  seqs.add(std::make_unique<Link>("Sequencer 2", make(std::make_unique<Seq2Page>(*this)),
                                  [this] { return std::string(s_.seq2.on ? "On" : "Off"); }));
  seqs.add(std::make_unique<Link>("Drum grid", make(std::make_unique<DrumGridPage>())));
  seqs.add(std::make_unique<Link>("Drums: jacks, record", drums_,
                                  [this] { return std::string(s_.drum.on ? "On" : "Off"); }));

  MenuPage &notes = folder(*main, "MIDI and clock");
  notes.add(std::make_unique<Link>("MIDI", midi, [this] {
    return std::string(s_.midi.voices > 3 ? "4" : s_.midi.voices > 1 ? "2" : "1") + (s_.midi.voices > 1 ? " voices" : " voice");
  }));
  notes.add(std::make_unique<Link>("Clock", clock, [this] { return fmt("%.0f BPM", s_.clock.bpm); }));
  notes.add(std::make_unique<Link>("Key / scale", make(std::make_unique<ScalePage>(*this)), [this] {
    return std::string(scale::KEY_NAMES[s_.scale.key % 12]) + " " + scale::SCALE_NAMES[s_.scale.type % scale::COUNT];
  }));

  MenuPage &controls = folder(*main, "Controls");
  controls.add(std::make_unique<Action>("All jacks and buttons", [this](Ui &u) {
    static_cast<PanelPage *>(panel_)->only(-1);
    u.push(panel_);
  }, [] { return std::string(">"); }));
  controls.add(std::make_unique<Link>("Buttons", make(std::make_unique<ControlsPage>("Buttons", "Button", s_.button))));
  controls.add(std::make_unique<Link>("Gate inputs", make(std::make_unique<ControlsPage>("Gate inputs", "Gate", s_.gateFn))));

  cal_ = make(std::make_unique<CalPage>(*this));
  sweep_ = make(std::make_unique<SweepPage>(*this));
  monitor_ = make(std::make_unique<MonitorPage>(*this));
  oct_ = make(std::make_unique<OctDriftPage>(*this, false));
  keyDrift_ = make(std::make_unique<OctDriftPage>(*this, true));
  thermal_ = make(std::make_unique<OctDriftPage>(*this, true, true));
  quick_ = make(std::make_unique<QuickPage>(*this));
  warm_ = make(std::make_unique<WarmupPage>(*this));
  adapt_ = make(std::make_unique<AdaptivePage>(*this));
  MenuPage &tuning = folder(*main, "Tuning");
  // The multi-octave drift page may have the V/oct jacks. Then these three can't work: they stay in the
  // menu, say so, and lead to the page that has the jacks (Stop is there).
  auto jacksFree = [this] { return host_.octStatus().state == octdrift::State::Off; };
  for (auto &[name, page] : std::initializer_list<std::pair<const char *, Page *>>{
           {"Tuner", tuner_}, {"VCO calibration", cal_}, {"Piano sweep", sweep_}}) {
    tuning.add(std::make_unique<Link>(name, page))->showIf(jacksFree);
    tuning.add(std::make_unique<Action>(name, [this](Ui &u) { u.push(oct_); }, [] { return std::string("drift test is on"); }))
        ->showIf([jacksFree] { return !jacksFree(); });
  }
  tuning.add(std::make_unique<Link>("Quick Cal / scale trim", quick_));
  tuning.add(std::make_unique<Link>("Multi-octave drift", oct_));
  tuning.add(std::make_unique<Link>("88-key drift", keyDrift_));
  tuning.add(std::make_unique<Link>("Thermal A/B test", thermal_));
  tuning.add(std::make_unique<Link>("Warm-up test", warm_));
  tuning.add(std::make_unique<Link>("Adaptive VCO test", adapt_));
  tuning.add(std::make_unique<Link>("Oscillator monitor", monitor_));
  tuning.add(std::make_unique<Link>("Pitch hold / quantize", drift));
  MenuPage &voct = folder(tuning, "V/oct setup");
  // The switch can't be read by the ESP, so tell the module where it stands
  voct.add(std::make_unique<Choice>("SW3 switch", std::vector<std::string>{"0..10 V", "-5..+5 V"},
                                    [this] { return host_.bipolar() ? 1 : 0; },
                                    [this](int v) { host_.setBipolar(v == 1); }));
  // v3.33: the note at 0 V, per oscillator. Tune the oscillator to it (Piano sweep shows how far off).
  {
    std::vector<std::string> names;
    for (int n = 24; n <= 72; n++) names.push_back(noteName(n));
    for (int o = 0; o < 2; o++)
      voct.add(std::make_unique<Choice>(o ? "V/oct B 0 V note" : "V/oct A 0 V note", names,
                                        [this, o] { return std::min(72, std::max(24, host_.voctZeroNote(o))) - 24; },
                                        [this, o](int v) { host_.setVoctZeroNote(o, 24 + v); }))
          ->showIf([this] { return host_.bipolar(); });
  }
  // An oscillator that plays too low or too high: whole octaves, for this jack only
  for (int o = 0; o < 2; o++)
    voct.add(std::make_unique<Number>(o ? "V/oct B octave" : "V/oct A octave",
                                      [this, o] { return (float)host_.voctOctave(o); },
                                      [this, o](float v) { host_.setVoctOctave(o, (int)std::lround(v)); }, -4, 4, 1,
                                      Number::Scale::Linear, "", 0));

  MenuPage &system = folder(*main, "System");
  system.add(std::make_unique<Link>("Screen", screen));
  system.add(std::make_unique<Link>("WiFi", wifi, [this] { return std::string(WIFI_MODE_NAMES[(int)s_.wifi]); }));
  system.add(std::make_unique<Link>("Bluetooth", make(std::make_unique<BluetoothPage>(*this))));
  system.add(std::make_unique<Link>("QR code (phone / web)", qr));
  system.add(std::make_unique<Link>("Shutdown", make(std::make_unique<ShutdownPage>(*this))));
  system.add(std::make_unique<Link>("Info", info));

  {  // the patch bank on the home screen
    auto some = std::make_unique<PatchesPage>(cables);
    PatchesPage *p = some.get();
    make(std::move(some));
    bank_ = make(std::make_unique<BankPage>(p));
  }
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

// While the monitor's warning is on the screen, the first touch only takes it away.
bool Ui::dismiss() {
  const bool was = warn_ != 0;
  warn_ = 0;
  return was;
}
void Ui::turn(int d) {
  if (!dismiss()) current()->turn(d, *this);
}
void Ui::press() {
  if (!dismiss()) current()->press(*this);
}
bool Ui::longPress() { return dismiss() || current()->longPress(*this); }
void Ui::back() {
  if (dismiss()) return;
  if (!current()->back(*this)) pop();
}
void Ui::home() {
  while (stack_.size() > 1) pop();
}
void Ui::showOutput(int cv, const std::string &note) {
  if (current() == panel_ && note.empty()) {  // v3.66: a button doesn't leave this page
    auto *p = static_cast<PanelPage *>(panel_);
    if (p->onlyJack() < 0 || p->editing()) return;
    static_cast<HomePage *>(home_)->show(cv, note);  // v3.67: it shows the gate and button of that CV
    p->only(cv < 0 || cv >= patch::NUM_OUT ? 0 : cv);
    return p->select(PanelPage::BUTTON + p->onlyJack());
  }
  home();
  static_cast<HomePage *>(home_)->show(cv, note);
}
void Ui::openTool(Tool t) {
  Page *p = t == Tool::Adaptive ? adapt_ : t == Tool::Warmup ? warm_ : t == Tool::Quick ? quick_ : t == Tool::Thermal ? thermal_ : t == Tool::KeyDrift ? keyDrift_ : t == Tool::OctDrift ? oct_ : t == Tool::Monitor ? monitor_ : t == Tool::Sweep ? sweep_ : cal_;
  if (current() == p) return;
  home();
  push(p);
}
Ui::Tool Ui::tool() const {
  const Page *p = current();
  return p == cal_ ? Tool::Calibration : p == sweep_ ? Tool::Sweep : p == monitor_ ? Tool::Monitor : p == oct_ ? Tool::OctDrift : p == keyDrift_ ? Tool::KeyDrift : p == thermal_ ? Tool::Thermal : p == quick_ ? Tool::Quick : p == warm_ ? Tool::Warmup : p == adapt_ ? Tool::Adaptive : Tool::None;
}
void Ui::drawTool(Canvas &c, const UiLive &l, ToolView &v) {  // all five are a MenuPage
  if (tool() == Tool::None) return draw(c, l);
  static_cast<MenuPage *>(current())->drawFor(c, l, *this, v);
}
void Ui::useTool(const std::string &label, int d) {
  if (tool() != Tool::None) static_cast<MenuPage *>(current())->use(*this, label, d);
}
void Ui::menu() {
  bool inMenu = current() == main_;
  home();
  if (!inMenu) push(main_);  // pressed in the menu = close it again
}

void Ui::draw(Canvas &c, const UiLive &l) {
  col::use(settings().light);
  current()->draw(c, l, *this);
  if (!warn_) return;
  // v3.41: an oscillator is further off than the limit of the monitor. On top of whatever page is open.
  int lines = 0;
  for (int i = 0; i < 2; i++) lines += warn_ >> i & 1;
  const int h = 46 + lines * 22, x = 16, w = Canvas::W - 2 * x;
  int y = (Canvas::H - h) / 2;
  c.fillRect(x, y, w, h, col::WARN);
  c.fillRect(x + 2, y + 2, w - 4, h - 4, col::PANEL);
  c.text(x + 12, y + 8, "Out of tune", col::WARN);
  for (int i = 0; i < 2; i++)
    if (warn_ >> i & 1)
      c.text(x + 12, y += 22, "Oscillator " + std::to_string(i + 1) + ": " + noteName(l.drift[i].monNote) + fmt(" %+.0f ct", l.drift[i].monDev),
             col::TEXT);
  c.text(x + 12, y + 28, "push = close", col::DIM, Font::Small);
}
