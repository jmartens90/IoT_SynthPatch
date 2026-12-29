// The Build page. rig_seq.cpp has the sequencer and the rules, rig_curve.cpp the drawings.
#include "rig.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "rig_id.h"

using namespace patch;

namespace rig {

constexpr int NEW = 1000;  // a choice of 1000 + an OutMode: make a new module with that function

static std::string outKey(int m, const char *part) { return "out" + std::to_string(m + 1) + "." + part; }
static std::string modKey(int c, const char *part) { return "mod" + std::to_string(c + 1) + "." + part; }

// ---------------------------------------------------------------- the settings
Rig::Rig() {
  patchio::forEachField(s_, [&](const char *name, const patchio::Field &fd) { index_.emplace(name, fd); });
}
void Rig::clear() { s_.defaults(), manyCables_ = false, modules_ = FIRST_MODULES, routes_ = FIRST_MODS; }

bool Rig::load(const std::string &key, const std::string &value) {
  const auto it = index_.find(key);
  if (key == "joins") manyCables_ = true;
  if (key == "out9.mode") modules_ = NUM_MODULES, routes_ = NUM_MODS;
  if (it == index_.end()) return false;  // a newer firmware: this app doesn't know it yet
  if (patchio::valueText(it->second) == value) return true;
  return patchio::set(s_, key, value);
}
void Rig::loaded() { mergeLfo(s_), joins::tidy(s_); }

bool Rig::put(const std::string &key, double v) {
  const Id d = parse(key);
  if (d.kind == 'r') {
    chooseRule(d.n, d.part, (int)std::lround(v));
    return true;
  }
  const auto it = index_.find(key);
  if (it == index_.end() || !patchio::set(s_, key, fmt("%.6g", v))) return false;
  const std::string text = patchio::valueText(it->second);  // what it became, within its limits
  for (auto &e : edits_)
    if (e.first == key) {
      e.second = text;
      return true;
    }
  edits_.push_back({key, text});
  return true;
}
double Rig::get(const std::string &key) const {
  const Id d = parse(key);
  if (d.kind == 'r') return std::atof(rulePart(d.n, d.part).c_str());
  const auto it = index_.find(key);
  return it == index_.end() ? 0 : std::strtod(patchio::valueText(it->second).c_str(), nullptr);
}

// ---------------------------------------------------------------- who is connected to what
int Rig::moduleOf(int jack) const {
  if (s_.extra[jack].jackKind != (uint8_t)JackKind::Module) return -1;
  const int m = s_.port[jack].jackMod;
  return jackModule((uint8_t)m);
}
std::vector<int> Rig::jacksOf(int m) const {
  std::vector<int> r;
  for (int j = 0; j < NUM_OUT; j++)
    if (moduleOf(j) == m) r.push_back(j);
  return r;
}
// Does anything need module m? A trigger or a cable from it, a V/oct jack, or a CV jack other than the given one
bool Rig::used(int m, int butNotByJack) const {
  for (int j : jacksOf(m))
    if (j != butNotByJack) return true;
  return usedInside(m);
}
bool Rig::usedInside(int m) const {
  for (VoctFunc f : s_.voct)
    if (voctModule(f) == m) return true;
  auto trig = [&](int t) { return t >= 0 && t < TRIG_COUNT && moduleOfTrig((uint8_t)t) == m; };
  auto src = [&](uint8_t v) { return moduleOfSrc((ModSrc)v) == m; };
  for (int c = 0; c < routes_; c++)
    if (s_.route(c).dst != m && src((uint8_t)s_.route(c).src)) return true;
  for (int k = 0; k < modules_; k++) {
    const OutCfg &o = s_.module(k);
    if (k == m || o.mode == OutMode::Off) continue;
    if (usesTrigger(o.mode) && trig(o.trigger)) return true;
    if ((o.mode == OutMode::LfoGated || o.mode == OutMode::Envelope) && trig(s_.ports(k).retrig - 1)) return true;
    if (o.mode == OutMode::Logic) {
      const RhythmCfg &r = s_.rhythmOf(k);
      if (r.op == (uint8_t)rhythm::Op::Compare ? r.inB % NUM_MODULES == m : trig(r.inB)) return true;
    }
  }
  for (const JoinCfg &j : s_.join)
    if (j.to && joins::moduleOf(j.to - 1) != m && trig(j.src)) return true;
  for (const SeqPortCfg &q : s_.seqPort)
    if (trig(q.run) || trig(q.dir) || trig(q.reset)) return true;
  for (const SeqBankCfg &q : s_.seqBank)
    if (trig(q.next) || trig(q.prev)) return true;
  if (trig(s_.bank.next) || trig(s_.bank.prev)) return true;
  for (uint8_t t : s_.bank.mute)
    if (trig(t)) return true;
  for (int p = 0; p < NUM_PADS; p++) {
    if (!s_.pads[p].file[0]) continue;
    if (trig(s_.pads[p].trigger)) return true;
    for (uint8_t v : s_.padFx[p].src)
      if (src(v)) return true;
  }
  return s_.dist.on && src(s_.dist.src);
}
// An empty module, if possible the one with the number of the jack. An empty module often still has the cable
// to its own jack (that is how a patch starts): that doesn't count, choose() takes it out.
int Rig::freeModule(int best) const {
  auto ok = [&](int m) { return s_.module(m).mode == OutMode::Off && !usedInside(m); };
  if (ok(best)) return best;
  for (int m = FIRST_MODULES; m < modules_; m++)  // the ones that are nobody's own
    if (ok(m)) return m;
  for (int m = NUM_OUT - 1; m >= 0; m--)  // from the end: the first jacks are the ones you use first
    if (ok(m)) return m;
  return -1;
}

// ---------------------------------------------------------------- names
static const char *modeName(OutMode m) { return m == OutMode::Off ? "Empty" : OUT_MODE_NAMES[(int)m]; }

// A module is called after the jack it plays: "CV 3 LFO", "V/oct A Wobble". On no jack: "Extra LFO"
std::string Rig::moduleName(int m) const {
  const auto js = jacksOf(m);
  const std::string mode = modeName(s_.module(m).mode);
  if (std::find(js.begin(), js.end(), m) != js.end()) return "CV " + std::to_string(m + 1) + " " + mode;
  if (!js.empty()) return "CV " + std::to_string(js[0] + 1) + " " + mode;
  for (int o = 0; o < 2; o++)
    if (voctModule(s_.voct[o]) == m) return (o ? "V/oct B " : "V/oct A ") + mode;
  int nth = 1;  // "Extra LFO 2": there is another one before it
  for (int k = 0; k < m; k++)
    nth += s_.module(k).mode == s_.module(m).mode && jacksOf(k).empty() && voctModule(s_.voct[0]) != k && voctModule(s_.voct[1]) != k;
  return "Extra " + mode + (nth > 1 ? " " + std::to_string(nth) : "");
}
std::string Rig::trigName(int t) const {
  if (t == TRIG_NONE || t < 0 || t >= TRIG_COUNT) return NOTHING;
  if (const int m = moduleOfTrig((uint8_t)t); m >= 0) return moduleName(m) + (t == trigHigh(m) ? " high" : t == trigEor(m) ? " at its top" : " ends");
  return TRIG_NAMES[t];
}
std::string Rig::sourceName(int v) const {
  if (v <= 0 || v >= (int)ModSrc::COUNT) return NOTHING;
  if (const int m = (ModSrc)v == ModSrc::Off ? -1 : moduleOfSrc((ModSrc)v); m >= 0) return moduleName(m);
  return MOD_SRC_NAMES[v];
}
std::string Rig::voctName(int o) const {
  const int m = voctModule(s_.voct[o]);
  return m >= 0 ? modeName(s_.module(m).mode) : VOCT_FUNC_NAMES[(int)s_.voct[o]];
}
std::string Rig::moves(int m) const {
  for (int k = 0; k < routes_; k++)
    if (const ModRoute &c = s_.route(k); moduleOfSrc(c.src) == m && c.dst < NUM_MODULES && c.dst != m) return "Moves " + moduleName(c.dst);
  return used(m, -1) ? "Used in this patch" : "Goes nowhere yet";
}
std::string Rig::jackText(int j) const {
  const int m = moduleOf(j), x = s_.extra[j].jackSrc;
  if (m >= 0) return s_.module(m).mode == OutMode::Off ? NOTHING : modeName(s_.module(m).mode);
  switch ((JackKind)s_.extra[j].jackKind) {
    case JackKind::Gate: return trigName(x);
    case JackKind::Value: return sourceName(x);
    case JackKind::VoctCopy: return x & 1 ? "Copy of V/oct B" : "Copy of V/oct A";
    case JackKind::Samples: return "Samples";
    default: return NOTHING;
  }
}
// "CV 1 Envelope, CV 2 Envelope": the modules that listen to this gate or button
std::string Rig::starts(int trig) const {
  std::string r;
  for (int m = 0; m < modules_; m++)
    if (usesTrigger(s_.module(m).mode) && (s_.module(m).trigger == trig || std::any_of(std::begin(s_.join), std::end(s_.join), [&](const JoinCfg &j) {
          return j.to == joins::inTrig(m) + 1 && j.src == trig;
        }))) r += (r.empty() ? "" : ", ") + moduleName(m);
  return r;
}
const char *paramName(OutMode m, ModParam p) {
  if (p == ModParam::Offset && (followsInput(m) || m == OutMode::SampleHold)) return "Signal";
  if (p == ModParam::Rate && m == OutMode::Wobble) return "Speed";
  if (p == ModParam::Fixed) return "Voltage";
  return MOD_PARAM_NAMES[(int)p];
}
// What a cable can move, the usual one first
std::vector<ModParam> paramsOf(OutMode m) {
  using P = ModParam;
  switch (m) {
    case OutMode::LfoGated: return {P::Rate, P::Depth, P::Offset, P::Level};
    case OutMode::Envelope: return {P::Decay, P::Attack, P::Sustain, P::Release, P::Peak, P::Level};
    case OutMode::Fixed: return {P::Fixed, P::Level};
    case OutMode::SampleHold: return {P::Offset, P::Depth, P::Level};
    case OutMode::Noise: return {P::Depth, P::Offset, P::Level};
    case OutMode::Quantizer: return {P::Offset, P::Level};
    case OutMode::Wobble: return {P::Offset, P::Depth, P::Rate, P::Level};
    default: return {P::Level};
  }
}
Amount amountOf(OutMode m, ModParam p) {
  switch (p) {
    case ModParam::Rate: return {"Hz", 50, 5};
    case ModParam::Attack: case ModParam::Decay: case ModParam::Release: return {"ms", 5000, 500};
    case ModParam::Sustain: case ModParam::Level: return {"%", 100, 50};
    case ModParam::Depth: if (m == OutMode::Wobble) return {"ct", 0.5, 0.0125}; return {"V", 10, 2.5};
    case ModParam::Offset: return {"V", 10, followsInput(m) || m == OutMode::SampleHold ? 5.0 : 2.5};  // 5 V = the signal as it is
    default: return {"V", 10, 5};
  }
}

// ---------------------------------------------------------------- numbers
Rig::Range Rig::range(const std::string &key) const {
  const Id d = parse(key);
  if (d.kind == 'r') {
    const switcher::Rule &r = rules_[d.n];
    if (d.part == "which") return {0, 127, 1, false};
    if (d.part == "n") return {1, r.when == switcher::When::Held ? 10.0 : 64.0, 1, false};
    if (r.source == switcher::Source::Control) return {0, 126, 1, false};
    return {outMin(r.which & 7) * 10, outMax(r.which & 7) * 10, 1, false};
  }
  const auto it = index_.find(key);
  if (it == index_.end()) return {0, 1, 1, false};
  const patchio::Field &fd = it->second;
  Range r{fd.min, fd.max, 1, false};
  const int n = std::max(0, whose(key));  // "out3...", "mod12..."
  const OutMode m = s_.module(n).mode;
  if (ends(key, "_ms")) return {1, 10000, 1, true};
  if (key.rfind("mod", 0) == 0 && ends(key, ".amount")) {
    const ModRoute &c = s_.route(n);
    const Amount a = amountOf(s_.module(c.dst).mode, c.param);
    return {-a.max, a.max, a.max >= 100 ? a.max / 100 : a.max <= 1 ? 1 / 1200.0 : 0.05, false};
  }
  if (key == "midi.glide") return {0, 1000, 5, false};
  if (key.rfind("pad", 0) == 0) {  // a sound of the SD card
    if (ends(key, ".attack")) return {0, 2000, 5, false};
    if (ends(key, ".decay")) return {5, PAD_DECAY_MAX, 1, true};
    if (ends(key, ".stretch")) return {0.25, 4, 0.01, true};
  }
  if (key == "clock.bpm") return {fd.min, fd.max, 1, false};
  if (fd.type != patchio::Field::F32) return r;
  if (ends(key, ".rate")) return {0.01, 50, 0.01, true};
  if (ends(key, ".depth")) return m == OutMode::Wobble ? Range{0.001, 0.5, 0.001, true} : Range{0, 5, 0.05, false};
  if (ends(key, ".peak")) return {0, outMax(n), 0.1, false};
  if (ends(key, ".fixed")) return {outMin(n), outMax(n), 0.05, false};
  r.step = fd.max <= 1 ? 0.01 : 0.05;
  return r;
}

static std::string msText(double v) { return v < 1000 ? fmt("%.0f ms", v) : fmt("%.2f s", v / 1000); }

std::string Rig::valueName(const std::string &key) {
  const Id d = parse(key);
  if (d.kind == 'r') {
    const switcher::Rule &r = rules_[d.n];
    if (d.part == "level" && r.source == switcher::Source::CvOut) return fmt("%.1f V", r.level / 10.0);
    if (d.part == "n") return std::to_string(r.n) + (r.when == switcher::When::Held ? " s" : " times");
    if (d.part == "which" && r.source == switcher::Source::Key) return noteName(r.which);
    return rulePart(d.n, d.part);
  }
  const auto it = index_.find(key);
  if (it == index_.end()) return "";
  const patchio::Field &fd = it->second;
  const double v = get(key);
  const int i = (int)v;
  if (fd.names) {
    if (fd.names == TRIG_NAMES) return trigName(i);
    if (fd.names == RETRIG_NAMES) return trigName(i ? i - 1 : TRIG_NONE);
    if (fd.names == MOD_SRC_NAMES) return sourceName(i);
    return fd.names[i];
  }
  if (key == "midi.channel") return i ? std::to_string(i) : "All";
  if (key == "midi.voices") return i == 1 ? "One key" : i == 2 ? "Low and high key" : i == 3 ? "Two in turn" : "Four in turn";
  if (ends(key, ".qscale")) return i ? scale::SCALE_NAMES[i - 1] : QSCALE_FIRST;
  const int n = std::max(0, whose(key));
  if (ends(key, "_ms") || key == "midi.glide") return key == "midi.glide" && v == 0 ? "Off" : msText(v);
  if (key.rfind("mod", 0) == 0 && ends(key, ".amount")) {
    const ModRoute &c = s_.route(n);
    const std::string unit = amountOf(s_.module(c.dst).mode, c.param).unit;
    return (unit == "ct" ? fmt("%+.0f ", v * 1200) : fmt(unit == "V" || unit == "Hz" ? "%+.2f " : "%+.0f ", v)) + unit;
  }
  if (fd.type == patchio::Field::U8 && fd.max == 1) return i ? "On" : "Off";
  if (key.rfind("pad", 0) == 0) {
    if (ends(key, ".decay") && v >= PAD_DECAY_MAX) return "Whole sound";
    if (ends(key, ".attack") || ends(key, ".decay")) return msText(v);
    if (ends(key, ".stretch")) return fmt("%.0f %%", v * 100);
  }
  if (fd.type == patchio::Field::F32) {
    if (key == "clock.bpm") return fmt("%.0f BPM", v);
    if (ends(key, ".rate")) return fmt(v < 10 ? "%.2f Hz" : "%.1f Hz", v);
    if (ends(key, ".depth")) return v < 0.1 ? "± " + fmt("%.0f ct", v * 1200) : "± " + fmt("%.2f V", v);
    if (fd.max <= 1) return fmt("%.0f %%", v * 100);
    return fmt("%.2f V", v);
  }
  if (fd.min < 0) return fmt("%+.0f", v);  // semitones
  if (key == "seq.bank" || key == "seq2.bank") return "Bank " + std::to_string(i + 1);
  if (key == "midi.bend") return fmt("± %.0f", v);
  return std::to_string(i);
}

Number Rig::number(const std::string &key) {
  const Range r = range(key);
  const double v = std::min(r.max, std::max(r.min, get(key)));
  Number n;
  n.title = title(key);
  n.text = valueName(key);
  n.pos = r.log ? std::log(v / r.min) / std::log(r.max / r.min) : (v - r.min) / (r.max - r.min);
  return n;
}
static double round3(double v) {  // 3 digits: 1234 -> 1230
  if (v <= 0) return v;
  const double f = std::pow(10, std::floor(std::log10(v)) - 2);
  return std::round(v / f) * f;
}
Edits Rig::slide(const std::string &key, double pos) {
  edits_.clear();
  const Range r = range(key);
  pos = std::min(1.0, std::max(0.0, pos));
  double v;
  if (r.log) v = round3(r.min * std::pow(r.max / r.min, pos));
  else v = std::round((r.min + pos * (r.max - r.min)) / r.step) * r.step;
  put(key, std::min(r.max, std::max(r.min, v)));
  return edits_;
}
Edits Rig::nudge(const std::string &key, int steps) {
  edits_.clear();
  const Range r = range(key);
  const double now = get(key);
  double v = now + steps * r.step;
  if (r.log && std::fabs(now) * 0.03 > r.step) v = round3(now * std::pow(1.03, steps));  // about 3 % at a time
  put(key, std::min(r.max, std::max(r.min, v)));
  return edits_;
}

// ---------------------------------------------------------------- tiles
Tile Rig::setting(const std::string &key, const std::string &title) {
  Tile t;
  t.id = key;
  t.title = title;
  t.value = valueName(key);
  const auto it = index_.find(key);
  if (it == index_.end()) return t;
  const patchio::Field &fd = it->second;
  if (fd.names || key == "midi.channel" || key == "midi.voices" || ends(key, ".qscale")) t.kind = Tile::Pick;
  else if (fd.type == patchio::Field::U8 && fd.min == 0 && fd.max == 1) t.kind = Tile::Flip, t.on = get(key) != 0;
  else t.kind = Tile::Number;
  return t;
}

// The colour of a kind of module: the list MCOL of the web page (patchpage.h)
static const char *tint(OutMode m) {
  static const char *const T[] = {"",    "lfo", "lfo", "env",  "gate", "gate",  "gate",  "fix", "clk",
                                  "clk", "lfo", "clk", "clk",  "gate", "lfo",   "pitch", "pitch", "lfo"};
  return (size_t)m < sizeof(T) / sizeof(T[0]) ? T[(int)m] : "";
}
std::string Rig::tintOf(const std::string &id) const {
  const Id d = parse(id);
  if (d.kind == 'v') return s_.voct[d.n] == VoctFunc::Drift ? "" : "pitch";
  if (d.kind == 'g' || d.kind == 'b') return "gate";
  const int m = d.kind == 'j' ? moduleOf(d.n) : d.kind == 'm' ? d.n : -1;
  if (m >= 0) return tint(s_.module(m).mode);
  return d.kind == 'j' && jackText(d.n) != NOTHING ? "gate" : "";
}

std::vector<Tile> Rig::grid(const std::string &section) {
  std::vector<Tile> t;
  auto add = [&](const std::string &id, const std::string &title, const std::string &value, const std::string &sub, bool on) {
    Tile x;
    x.id = id, x.title = title, x.value = value, x.sub = sub, x.on = on;
    if (on) x.tint = tintOf(id);
    t.push_back(x);
  };
  if (section == "jacks") {
    for (int o = 0; o < 2; o++) {
      add(mid('v', o), o ? "V/oct B" : "V/oct A", voctName(o), "", s_.voct[o] != VoctFunc::Drift);
      if (!curve(mid('v', o)).y.empty()) t.back().curve = mid('v', o);
    }
    for (int j = 0; j < NUM_OUT; j++) {
      const int m = moduleOf(j);
      std::string sub;
      if (m >= 0 && usesTrigger(s_.module(m).mode) && s_.module(m).trigger != TRIG_NONE) sub = trigName(s_.module(m).trigger);
      const std::string v = jackText(j);
      add(mid('j', j), "CV " + std::to_string(j + 1), v, sub, v != NOTHING);
      if (v == NOTHING) t.back().then = mid('j', j, "mode");
      else if (!curve(mid('j', j)).y.empty()) t.back().curve = mid('j', j);
    }
    for (int m = 0; m < modules_; m++) {  // what works inside, without a jack of its own
      if (s_.module(m).mode == OutMode::Off || !jacksOf(m).empty() || voctModule(s_.voct[0]) == m || voctModule(s_.voct[1]) == m) continue;
      add(mid('m', m), "Extra", moduleName(m).substr(6), moves(m), true);
      if (!curve(mid('m', m)).y.empty()) t.back().curve = mid('m', m);
    }
  } else if (section == "gates" || section == "buttons") {
    const bool gate = section == "gates";
    for (int n = 0; n < NUM_OUT; n++) {
      const BtnFunc f = gate ? s_.gateFn[n].func : s_.button[n].func;
      const std::string st = starts(gate ? n : TRIG_BTN1 + n);
      const bool plain = f == BtnFunc::None;
      add(mid(gate ? 'g' : 'b', n), (gate ? "Gate " : "Button ") + std::to_string(n + 1),
          plain ? (st.empty() ? NOTHING : "Starts " + st) : BTN_FUNC_NAMES[(int)f], plain || st.empty() ? "" : "Starts " + st,
          !st.empty() || (f != BtnFunc::None && f != BtnFunc::Select));
    }
  } else if (section == "seq1" || section == "seq2") {
    t = seqTiles(section == "seq2");
    ruleTiles(true, t);
  } else if (section == "patchrules") {
    ruleTiles(false, t);
  } else if (section == "settings") {
    t = {setting("clock.bpm", "Tempo"),          setting("clock.source", "Clock"),
         setting("scale.key", "Key"),            setting("scale.type", "Scale"),
         setting("midi.channel", "MIDI channel"), setting("midi.voices", "MIDI keys"),
         setting("midi.glide", "Glide"),         setting("midi.bend", "Pitch bend"),
         setting("scale.midi", "MIDI keys to scale"), setting("scale.seq", "Sequence to scale"),
         setting("midi.driftcorr", "Correct the pitch"), setting("clock.beats", "Beats in a bar")};
  }
  return t;
}

void Rig::moduleTiles(int m, std::vector<Tile> &t) {
  const OutCfg &o = s_.module(m);
  auto set = [&](const char *part, const char *title) { t.push_back(setting(outKey(m, part), title)); };
  if (o.mode == OutMode::Off) return;
  const bool logic = o.mode == OutMode::Logic, cmp = logic && s_.rhythmOf(m).op == (uint8_t)rhythm::Op::Compare;
  if (logic) set("op", "Rule");
  if (usesTrigger(o.mode) && !cmp) set("gate", logic ? "Input A" : o.mode == OutMode::MidiPitch ? "Voice" : "Trigger");
  switch (o.mode) {
    case OutMode::LfoGated:
      set("shape", "Shape");
      set("sync", "Follow the clock");
      if (!o.sync) set("rate", "Speed");
      break;
    case OutMode::Envelope:
      set("attack_ms", "Attack"), set("decay_ms", "Decay"), set("sustain", "Sustain"), set("release_ms", "Release"), set("peak", "Height");
      break;
    case OutMode::Fixed: set("fixed", "Voltage"); break;
    case OutMode::Euclid: set("steps", "Steps"), set("hits", "Hits"), set("rotate", "Rotate"); break;
    case OutMode::Drums: set("voice", "Drum"), set("map", "Style"), set("fill", "Busy"); break;
    case OutMode::Noise: set("noise", "Colour"); break;
    case OutMode::Quantizer:
      set("qscale", "Scale");
      if (s_.extraOf(m).qscale) set("qkey", "Key");
      break;
    case OutMode::Wobble: set("wobble", "Type"), set("depth", "Depth"), set("rate", "Speed"); break;
    case OutMode::Logic:
      if (cmp) set("inb", "Compare"), t.back().value = moduleName(s_.rhythmOf(m).inB % NUM_MODULES), set("cmp_level", "Above");
      else if (s_.rhythmOf(m).op <= (uint8_t)rhythm::Op::Nor) set("inb", "Input B");
      if (s_.rhythmOf(m).op == (uint8_t)rhythm::Op::Bernoulli || s_.rhythmOf(m).op == (uint8_t)rhythm::Op::BernoulliInv) set("chance", "Chance");
      break;
    default: break;
  }
  if (usesDiv(o)) set("div", "Note length");
  if (swings(o.mode)) set("depth", "Depth"), set("offset", "Offset");
  if (o.mode == OutMode::Euclid || o.mode == OutMode::Drums) set("chance", "Chance"), set("ratchet", "Repeats");
  // the cables that come in
  int free = -1;
  for (int c = 0; c < routes_; c++) {
    const ModRoute &r = s_.route(c);
    if (r.src == ModSrc::Off) {
      if (free < 0) free = c;
      continue;
    }
    if (r.dst != m) continue;
    Tile x;
    x.id = mid('c', c);
    x.title = std::string("Cable to ") + paramName(o.mode, r.param);
    x.value = valueName(modKey(c, "src"));
    x.sub = valueName(modKey(c, "amount"));
    x.on = true;
    t.push_back(x);
  }
  if (free >= 0) {
    Tile x;
    x.kind = Tile::Pick;
    x.id = mid('m', m, "add");
    x.title = "Add a cable";
    x.value = "Choose a source";
    t.push_back(x);
  }
  if (o.mode == OutMode::Envelope) set("cycle", "Loop"), set("fromzero", "Start at 0"), set("curve", "Natural fade");
  if (o.mode == OutMode::Envelope || o.mode == OutMode::LfoGated) set("retrig", "Restart");
  if (outputChoices(o.mode) != 1) set("output", "Output");
  if (!givesNotes(o.mode)) set("level", "Level");  // less of a pitch would be out of tune
}

std::vector<Tile> Rig::detail(const std::string &id) {
  if (id == "sm") return soundTiles();
  const Id d = parse(id);
  std::vector<Tile> t;
  auto special = [&](Tile::Kind k, const char *part, const char *title, const std::string &value) {
    Tile x;
    x.kind = k, x.id = mid(d.kind, d.n, part), x.title = title, x.value = value;
    t.push_back(x);
  };
  if (d.kind == 'j') {
    const int m = moduleOf(d.n);
    special(Tile::Pick, "mode", "Function", jackText(d.n));
    if (m >= 0) moduleTiles(m, t);
    special(Tile::Pick, "plays", "The same as", m < 0 ? jackText(d.n) : jacksOf(m).size() < 2 && m == d.n ? "Its own" : moduleName(m));
  } else if (d.kind == 'm') {
    special(Tile::Pick, "mode", "Function", modeName(s_.module(d.n).mode));
    if (s_.module(d.n).mode == OutMode::Off) return t;
    std::string to;
    for (const Choice &c : choices(mid('m', d.n, "to")))
      if (c.on) to += (to.empty() ? "" : ", ") + c.text;
    special(Tile::Several, "to", "Goes to", to.empty() ? NOTHING : to);
    moduleTiles(d.n, t);
  } else if (d.kind == 'v') {
    const VoctFunc f = s_.voct[d.n];
    const int m = voctModule(f);
    special(Tile::Pick, "plays", "Plays", voctName(d.n));
    if (voctVoice(f) >= 0)
      for (auto k : {std::make_pair("midi.voices", "MIDI keys"), std::make_pair("midi.channel", "MIDI channel"),
                     std::make_pair("midi.glide", "Glide"), std::make_pair("midi.bend", "Pitch bend")})
        t.push_back(setting(k.first, k.second));
    if (voctSeq(f, d.n)) {
      const auto q = seqTiles(voctSeq(f, d.n) == 2 && s_.seq2.on);
      t.insert(t.end(), q.begin(), q.end());
    }
    if (m >= 0) moduleTiles(m, t);
  } else if (d.kind == 'g' || d.kind == 'b') {
    const bool gate = d.kind == 'g';
    const ButtonCfg &b = gate ? s_.gateFn[d.n] : s_.button[d.n];
    const std::string key = (gate ? "gate" : "btn") + std::to_string(d.n + 1);
    t.push_back(setting(key + ".func", "Function"));
    if (b.func == BtnFunc::Transpose || b.func == BtnFunc::TransposeLatch) t.push_back(setting(key + ".semis", "Semitones"));
    const std::string st = starts(gate ? d.n : TRIG_BTN1 + d.n);
    special(Tile::Several, "starts", "Starts", st.empty() ? NOTHING : st);
  } else if (d.kind == 'c') {
    const ModRoute &c = s_.route(d.n);
    special(Tile::Pick, "src", "From", c.src == ModSrc::Off ? NOTHING : valueName(modKey(d.n, "src")));
    if (c.src == ModSrc::Off) return t;
    if (c.src == ModSrc::Cc) t.push_back(setting(modKey(d.n, "cc"), "CC number"));
    special(Tile::Pick, "param", "Moves", paramName(s_.module(c.dst).mode, c.param));
    t.push_back(setting(modKey(d.n, "amount"), "Amount"));
    if (const int m = moduleOfSrc(c.src); m >= 0) {
      Tile x;
      x.id = mid('m', m), x.title = "Settings of", x.value = moduleName(m), x.on = true;
      t.push_back(x);
    }
  } else if (d.kind == 'r') {
    t = ruleDetail(d.n, d.part == "bank");
  } else if (d.kind == 'p') {
    t = soundDetail(d.n);
  }
  return t;
}

std::string Rig::title(const std::string &id) {
  if (isPort(id)) return portTitle(id);
  if (id == "sm") return "Samples";
  const Id d = parse(id);
  const std::string n = std::to_string(d.n + 1);
  std::string who;
  switch (d.kind) {
    case 'j': who = "CV " + n; break;
    case 'm': who = moduleName(d.n); break;
    case 'r': who = "Rule " + n; break;
    case 'g': who = "Gate " + n; break;
    case 'b': who = "Button " + n; break;
    case 'v': who = d.n ? "V/oct B" : "V/oct A"; break;
    case 'p': who = "Sound " + n; break;
    case 'c': who = "Cable to " + moduleName(s_.route(d.n).dst); break;
    default: break;
  }
  if (d.kind) {
    if (d.part == "starts") return who + " starts";
    if (d.part == "to") return who + " goes to";
    if (d.part == "add") return "New cable from";
    if (d.kind == 'r') {
      for (const Tile &t : ruleDetail(d.n, false))
        if (t.id == id) return t.title;
      return d.part == "addpatch" || d.part == "addbank" ? "When" : who;
    }
    if (d.part == "plays") return who + (d.kind == 'j' ? " the same as" : " plays");
    if (d.part == "mode") return who + ": function";
    if (d.part == "src") return "Cable from";
    if (d.part == "param") return "Cable moves";
    return who;
  }
  // a setting: the name its tile has
  std::vector<Tile> all = grid("settings");
  if (id.rfind("seq", 0) == 0) {
    if (ends(id, "steps")) return id.find(".b") == std::string::npos ? "Steps in bank 1" : "Steps in bank " + std::string(1, id[id.find(".b") + 2]);
    all = seqTiles(id[3] == '2');
  }
  const int m = whose(id);
  if (id.rfind("out", 0) == 0 && m >= 0) {
    all.clear();
    moduleTiles(m, all);
    who = moduleName(m) + ": ";
  } else if (id.rfind("pad", 0) == 0 && m >= 0 && m < NUM_PADS) {
    all = soundDetail(m);
    who = std::string(s_.pads[m].file) + ": ";
  } else if (id.rfind("mod", 0) == 0) {
    who = "Cable: ";
    all = {setting(id, ends(id, ".cc") ? "CC number" : "Amount")};
  } else if (id.rfind("gate", 0) == 0 || id.rfind("btn", 0) == 0) {
    const bool gate = id[0] == 'g';
    return (gate ? "Gate " : "Button ") + std::string(1, id[gate ? 4 : 3]) + (ends(id, ".semis") ? ": semitones" : ": function");
  }
  for (const Tile &t : all)
    if (t.id == id) return who + t.title;
  return id;
}

// ---------------------------------------------------------------- the lists to choose from
std::vector<Choice> Rig::modes(int now) const {
  static const struct {
    OutMode m;
    const char *sub, *group;
  } LIST[] = {
      {OutMode::Off, "", "Shapes"},
      {OutMode::Envelope, "Opens with each key", "Shapes"},
      {OutMode::LfoGated, "A slow wave", "Shapes"},
      {OutMode::SampleHold, "A new voltage per trigger", "Shapes"},
      {OutMode::Wobble, "Moves a pitch a little", "Shapes"},
      {OutMode::Noise, "White, pink, brown, blue", "Shapes"},
      {OutMode::Fixed, "Always the same voltage", "Shapes"},
      {OutMode::Gate, "High while a key is down", "Rhythm"},
      {OutMode::Clock, "Pulses in tempo", "Rhythm"},
      {OutMode::Euclid, "Hits spread over steps", "Rhythm"},
      {OutMode::Drums, "One drum of a pattern", "Rhythm"},
      {OutMode::Logic, "Two gates into one", "Rhythm"},
      {OutMode::MidiPitch, "The note of a MIDI voice", "Notes"},
      {OutMode::SeqPitch, "The note of the sequencer", "Notes"},
      {OutMode::Quantizer, "Moves a voltage to a scale", "Notes"},
      {OutMode::Velocity, "How hard you play", "Notes"},
      {OutMode::ModWheel, "The mod wheel", "Notes"},
  };
  std::vector<Choice> r;
  for (const auto &x : LIST) r.push_back({(int)x.m, x.m == OutMode::Off ? NOTHING : OUT_MODE_NAMES[(int)x.m], x.sub, x.group, (int)x.m == now});
  return r;
}

// The value in use must always be in the list, also when it is one the list leaves out
static void keepCurrent(std::vector<Choice> &r, int now, const std::string &name) {
  for (Choice &c : r)
    if (c.value == now) {
      c.on = true;
      return;
    }
  r.insert(r.begin() + (r.empty() ? 0 : 1), {now, name, "", r.empty() ? "" : r[0].group, true});
}

std::vector<Choice> Rig::triggers(int now, int self) const {
  std::vector<Choice> r;
  auto add = [&](const char *group, int t, const std::string &name = "") { r.push_back({t, name.empty() ? trigName(t) : name, "", group}); };
  add("Keys", TRIG_NONE, NOTHING);
  for (int t : {TRIG_VOCTA, TRIG_VOCTB, TRIG_MIDI_ANY, TRIG_MIDI1, TRIG_MIDI2, TRIG_MIDI3, TRIG_MIDI4}) add("Keys", t);
  for (int i = 0; i < 8; i++) add("Gates", i);
  for (int i = 0; i < 8; i++) add("Buttons", TRIG_BTN1 + i);
  for (int t : {TRIG_CLOCK, TRIG_DOWNBEAT, TRIG_SEQ, TRIG_SEQ2}) add("Clock", t);
  for (int i = 0; i < TRIG_MIDI3 - TRIG_CLKDIV1; i++) add("Clock", TRIG_CLKDIV1 + i);
  for (int m = 0; m < modules_; m++) {
    if (m == self || s_.module(m).mode == OutMode::Off) continue;
    add("This patch", trigHigh(m));
    if (outputChoices(s_.module(m).mode) & 0b1000) add("This patch", trigEoc(m));
  }
  for (int i = 0; i < 8; i++) add("Drums", TRIG_DSEQ1 + i);
  add("Drums", TRIG_AUDIO_L), add("Drums", TRIG_AUDIO_R);
  if (now >= 0 && now < TRIG_COUNT) keepCurrent(r, now, trigName(now));
  return r;
}

std::vector<Choice> Rig::sources(int now, int self) const {
  std::vector<Choice> r;
  auto add = [&](const char *group, ModSrc v, const std::string &name = "") {
    r.push_back({(int)v, name.empty() ? sourceName((int)v) : name, "", group});
  };
  using S = ModSrc;
  add("Keys", S::Off, NOTHING);
  for (S v : {S::ModWheel, S::Bend, S::Vel1, S::Vel2, S::PitchMidi1, S::PitchMidi2, S::Cc}) add("Keys", v);
  for (int m = 0; m < modules_; m++)
    if (m != self && s_.module(m).mode != OutMode::Off) add("This patch", modSrcOf(m));
  // a new one, that then works inside, without a jack
  for (OutMode m : {OutMode::LfoGated, OutMode::Envelope, OutMode::SampleHold, OutMode::Noise}) r.push_back({NEW + (int)m, OUT_MODE_NAMES[(int)m], "A new one", "New"});
  for (int i = 0; i < 8; i++) add("Gates", (S)((int)S::Gate1 + i));
  for (int i = 0; i < 8; i++) add("Buttons", (S)((int)S::Btn1 + i));
  for (S v : {S::PitchSeq1, S::PitchSeq2, S::AudioL, S::AudioR}) add("Other", v);
  if (now >= 0 && now < (int)S::COUNT) keepCurrent(r, now, sourceName(now));
  return r;
}

std::vector<Choice> Rig::choices(const std::string &id) {
  const Id d = parse(id);
  std::vector<Choice> r;
  if (isPort(id)) return portChoices(id);
  if (d.kind == 'p') return soundChoices(d.n);
  if (d.kind == 'j' && d.part == "mode") {
    const int m = moduleOf(d.n);
    return modes(m >= 0 ? (int)s_.module(m).mode : s_.extra[d.n].jackKind ? -1 : 0);
  }
  if (d.kind == 'm' && d.part == "mode") return modes((int)s_.module(d.n).mode);
  if (d.kind == 'j' && d.part == "plays") {  // value = 1000 x JackKind + which one
    const int kind = s_.extra[d.n].jackKind, now = kind * 1000 + (kind ? s_.extra[d.n].jackSrc : s_.port[d.n].jackMod);
    r.push_back({JACK_NOTHING, NOTHING, "", ""});
    for (int m = 0; m < modules_; m++)
      if (s_.module(m).mode != OutMode::Off) r.push_back({jackValue(m), moduleName(m), "", ""});
    r.push_back({(int)JackKind::VoctCopy * 1000, "Copy of V/oct A", "", ""});
    r.push_back({(int)JackKind::VoctCopy * 1000 + 1, "Copy of V/oct B", "", ""});
    if (jackText(d.n) == NOTHING) r[0].on = true;
    else keepCurrent(r, now, jackText(d.n));
    return r;
  }
  if (d.kind == 'v' && d.part == "plays") {
    using F = VoctFunc;
    for (F f : {F::Voice1, F::Voice2, F::Voice3, F::Voice4, F::Seq1, F::Seq2}) r.push_back({(int)f, VOCT_FUNC_NAMES[(int)f], "", "Notes"});
    r.push_back({NEW + (int)OutMode::Wobble, "Wobble", "Its pitch now, unsteady", "Change it"});
    r.push_back({NEW + (int)OutMode::Quantizer, "Quantizer", "Its pitch now, in a scale", "Change it"});
    r.push_back({(int)F::Samples, "Samples", "", "Other"});
    r.push_back({(int)F::Drift, "Drift hold", "Holds one pitch", "Other"});
    for (int m = 0; m < modules_; m++)
      if (s_.module(m).mode != OutMode::Off) r.push_back({(int)F::Mod1 + m, moduleName(m), "", "Other"});
    keepCurrent(r, (int)s_.voct[d.n], voctName(d.n));
    return r;
  }
  if (d.kind == 'm' && d.part == "to") {
    for (int o = 0; o < 2; o++) r.push_back({NUM_OUT + o, o ? "V/oct B" : "V/oct A", "", "", voctModule(s_.voct[o]) == d.n});
    for (int j = 0; j < NUM_OUT; j++) {
      const bool on = moduleOf(j) == d.n;
      const std::string has = jackText(j);
      r.push_back({j, "CV " + std::to_string(j + 1), on || has == NOTHING ? "" : "Now: " + has, "", on});
    }
    return r;
  }
  if ((d.kind == 'g' || d.kind == 'b') && d.part == "starts") {
    const int trig = d.kind == 'g' ? d.n : TRIG_BTN1 + d.n;
    for (int m = 0; m < modules_; m++) {
      if (!usesTrigger(s_.module(m).mode) || s_.module(m).mode == OutMode::MidiPitch) continue;
      const int t = s_.module(m).trigger;
      r.push_back({m, moduleName(m), t == trig || t == TRIG_NONE ? "" : "Now: " + trigName(t), "", t == trig});
    }
    return r;
  }
  if (d.kind == 'r') return ruleChoices(d.n, d.part);
  if (d.kind == 'm' && d.part == "add") return sources(0, d.n);
  if (d.kind == 'c' && d.part == "src") return sources((int)s_.route(d.n).src, s_.route(d.n).dst);
  if (d.kind == 'c' && d.part == "param") {
    const ModRoute &c = s_.route(d.n);
    const OutMode m = s_.module(c.dst).mode;
    for (ModParam p : paramsOf(m)) r.push_back({(int)p, paramName(m, p), "", ""});
    keepCurrent(r, (int)c.param, paramName(m, c.param));
    return r;
  }
  // a setting of the firmware
  const auto it = index_.find(id);
  if (it == index_.end()) return r;
  const patchio::Field &fd = it->second;
  const int now = (int)get(id), m = id.rfind("out", 0) == 0 ? whose(id) : -1;
  if (m >= 0 && ends(id, ".gate") && s_.module(m).mode == OutMode::MidiPitch) {
    for (int t : {TRIG_MIDI1, TRIG_MIDI2, TRIG_MIDI3, TRIG_MIDI4}) r.push_back({t, TRIG_NAMES[t], "", ""});
    keepCurrent(r, now, trigName(now));
    return r;
  }
  if (m >= 0 && ends(id, ".inb") && s_.rhythmOf(m).op == (uint8_t)rhythm::Op::Compare) {
    for (int k = 0; k < modules_; k++) r.push_back({k, moduleName(k), "", "", now % NUM_MODULES == k});
    return r;
  }
  if (fd.names == TRIG_NAMES) return triggers(now, m);
  if (fd.names == PAD_OUT_NAMES) {
    for (int k = 0; k < 8; k++) r.push_back({k, k == PAD_OUT_NONE ? NOTHING : PAD_OUT_NAMES[k], "", "", k == now});
    return r;
  }
  if (fd.names == RETRIG_NAMES) {  // the same list, one further
    r = triggers(now ? now - 1 : TRIG_NONE, m);
    for (Choice &c : r) c.value++;
    return r;
  }
  if (ends(id, ".output"))
    for (int k = 0; k < (int)JackOut::COUNT; k++)
      if (outputChoices(s_.module(m).mode) >> k & 1) r.push_back({k, JACK_OUT_NAMES[k], "", "", k == now});
  if (!r.empty()) return r;
  if (fd.type != patchio::Field::U8) return r;
  for (int v = (int)fd.min; v <= (int)fd.max; v++) {
    std::string name = fd.names ? fd.names[v] : std::to_string(v);
    if (id == "midi.channel" && !v) name = "All";
    if (ends(id, ".qscale")) name = v ? scale::SCALE_NAMES[v - 1] : QSCALE_FIRST;
    if (id == "midi.voices") name = v == 1 ? "One key" : v == 2 ? "Low and high key" : v == 3 ? "Two in turn" : "Four in turn";
    r.push_back({v, name, "", "", v == now});
  }
  return r;
}

// ---------------------------------------------------------------- changes
// Another function for module m, with settings that make it do something right away
void Rig::setMode(int m, OutMode mode) {
  const OutMode was = s_.module(m).mode;
  if (was == mode) return;
  put(outKey(m, "mode"), (int)mode);
  int trig = s_.module(m).trigger;
  if (was == OutMode::Off || was == OutMode::MidiPitch || trig == TRIG_NONE) trig = m == 1 ? TRIG_VOCTB : TRIG_VOCTA;  // the keys, or the sequencer
  switch (mode) {
    case OutMode::LfoGated: case OutMode::Quantizer: put(outKey(m, "gate"), TRIG_NONE); break;
    case OutMode::MidiPitch: put(outKey(m, "gate"), TRIG_MIDI1); break;
    case OutMode::Logic: put(outKey(m, "gate"), 0), put(outKey(m, "inb"), 1); break;
    default: if (usesTrigger(mode)) put(outKey(m, "gate"), trig);
  }
  if (mode == OutMode::Wobble) put(outKey(m, "depth"), WOBBLE_DEPTH), put(outKey(m, "rate"), WOBBLE_RATE);
  else if (was == OutMode::Wobble) put(outKey(m, "depth"), 2.5), put(outKey(m, "rate"), 1);
  if (was == OutMode::Off) put(outKey(m, "level"), 1);
  if (!(outputChoices(mode) >> s_.extraOf(m).output & 1)) put(outKey(m, "output"), 0);
  // cables to a knob it doesn't have any more
  const auto ps = paramsOf(mode);
  for (int c = 0; c < routes_; c++)
    if (s_.route(c).src != ModSrc::Off && s_.route(c).dst == m && (mode == OutMode::Off || std::find(ps.begin(), ps.end(), s_.route(c).param) == ps.end()))
      put(modKey(c, "src"), 0);
}

int Rig::newModule(OutMode mode) {
  const int m = freeModule(modules_ > NUM_OUT ? NUM_OUT : NUM_OUT - 1);
  if (m < 0) {
    problem_ = "All " + std::to_string(modules_) + " functions are in use. Empty one first";
    return -1;
  }
  for (int j : jacksOf(m)) put(outKey(j, "jackkind"), 0), put(outKey(j, "jackout"), 0), put(outKey(j, "jack"), JACK_NOTHING);
  setMode(m, mode);
  return m;
}

Edits Rig::choose(const std::string &id, int v) {
  if (choose1(id, v).empty()) return {};
  settle();
  return edits_;
}
Edits Rig::choose1(const std::string &id, int v) {
  edits_.clear();
  problem_.clear();
  const Id d = parse(id);
  auto plug = [&](int j, int m) { put(outKey(j, "jackkind"), 0), put(outKey(j, "jackout"), 0), put(outKey(j, "jack"), jackValue(m)); };
  if ((d.kind == 'j' || d.kind == 'm') && d.part == "mode") {
    if (v < 0 || v >= (int)OutMode::COUNT || v == (int)OutMode::Lfo) return {};
    if (d.kind == 'm') {
      setMode(d.n, (OutMode)v);
      return edits_;
    }
    int m = moduleOf(d.n);
    if (m >= 0 && (int)s_.module(m).mode == v) return {};
    if (!v) {  // unplug, and clear the module when nothing else needs it
      if (m >= 0 && !used(m, d.n)) setMode(m, OutMode::Off);
      plug(d.n, -1);
      return edits_;
    }
    // Another jack or module needs this one as it is: then the jack gets a module of its own
    if (m < 0 || used(m, d.n)) m = freeModule(d.n);
    if (m < 0) {
      problem_ = "All " + std::to_string(modules_) + " functions are in use. Empty one first";
      return {};
    }
    if (s_.module(m).mode == OutMode::Off)
      for (int j : jacksOf(m))
        if (j != d.n) plug(j, -1);  // else that jack would start to play it too
    setMode(m, (OutMode)v);
    if (moduleOf(d.n) != m) plug(d.n, m);
  } else if (d.kind == 'j' && d.part == "plays") {
    if (v < 1000) plug(d.n, jackModule((uint8_t)v));
    else put(outKey(d.n, "jackkind"), v / 1000), put(outKey(d.n, "jacksrc"), v % 1000);
  } else if (d.kind == 'v' && d.part == "plays") {
    const VoctFunc was = s_.voct[d.n];
    const int old = voctModule(was);
    if (v >= NEW) {  // what it plays now goes through a new module
      int c = 0;
      while (c < routes_ && s_.route(c).src != ModSrc::Off) c++;
      if (c == NUM_MODS) {
        problem_ = "All " + std::to_string(routes_) + " cables are in use";
        return {};
      }
      static const ModSrc VOICE[] = {ModSrc::PitchMidi1, ModSrc::PitchMidi2, ModSrc::PitchMidi3, ModSrc::PitchMidi4};
      const int voice = voctVoice(was), seq = voctSeq(was, d.n);
      const ModSrc pitch = old >= 0 ? modSrcOf(old) : seq ? (seq == 2 ? ModSrc::PitchSeq2 : ModSrc::PitchSeq1) : VOICE[voice >= 0 ? voice : d.n];
      const int m = newModule((OutMode)(v - NEW));
      if (m < 0) return {};
      put(modKey(c, "to"), m), put(modKey(c, "param"), (int)ModParam::Offset), put(modKey(c, "amount"), 5), put(modKey(c, "src"), (int)pitch);
      put(d.n ? "voct.b" : "voct.a", (int)VoctFunc::Mod1 + m);
      return edits_;
    }
    put(d.n ? "voct.b" : "voct.a", v);
    if (old >= 0 && voctModule(s_.voct[d.n]) != old && !used(old, -1)) setMode(old, OutMode::Off);
    if (v == (int)VoctFunc::Seq2 && !s_.seq2.on && !s_.seq.source) put("seq2.on", 1);
    const int voice = voctVoice((VoctFunc)v);
    if (voice == 1 && s_.midi.voices < 2) put("midi.voices", 2);
    if (voice >= 2) put("midi.voices", 4);
  } else if (d.kind == 'm' && d.part == "to") {
    if (v >= NUM_OUT) {
      const bool on = voctModule(s_.voct[v - NUM_OUT]) == d.n;
      put(v == NUM_OUT ? "voct.a" : "voct.b", on ? (int)VoctFunc::Voice1 + v - NUM_OUT : (int)VoctFunc::Mod1 + d.n);
    } else if (v >= 0) {
      plug(v, moduleOf(v) == d.n ? -1 : d.n);
    }
  } else if ((d.kind == 'g' || d.kind == 'b') && d.part == "starts") {
    if (v < 0 || v >= modules_) return {};
    const int trig = d.kind == 'g' ? d.n : TRIG_BTN1 + d.n;
    put(outKey(v, "gate"), s_.module(v).trigger == trig ? TRIG_NONE : trig);
  } else if (d.kind == 'm' && d.part == "add") {
    if (!v) return {};
    for (int c = 0; c < routes_; c++) {
      if (s_.route(c).src != ModSrc::Off) continue;
      if (v >= NEW) {
        const int made = newModule((OutMode)(v - NEW));
        if (made < 0) return {};
        v = (int)modSrcOf(made);
      }
      const ModParam p = paramsOf(s_.module(d.n).mode)[0];
      put(modKey(c, "to"), d.n), put(modKey(c, "param"), (int)p), put(modKey(c, "amount"), amountOf(s_.module(d.n).mode, p).start);
      put(modKey(c, "src"), v);
      return edits_;
    }
    problem_ = "All " + std::to_string(routes_) + " cables are in use";
  } else if (d.kind == 'c' && d.part == "src") {
    if (v >= NEW) {
      const int made = newModule((OutMode)(v - NEW));
      if (made < 0) return {};
      v = (int)modSrcOf(made);
    }
    put(modKey(d.n, "src"), v);
  } else if (d.kind == 'c' && d.part == "param") {
    put(modKey(d.n, "param"), v);
    put(modKey(d.n, "amount"), amountOf(s_.module(s_.route(d.n).dst).mode, (ModParam)v).start);  // another unit
  } else if (d.kind == 'r') {
    chooseRule(d.n, d.part, v);
  } else if (d.kind == 'p') {
    chooseSound(d.n, v);
  } else if (isPort(id)) {
    choosePort(id, v);
  } else if (!d.kind) {
    put(id, v);
    if (id.rfind("pad", 0) == 0 && ends(id, ".out")) soundJacks(v);
  }
  return edits_;
}
Edits Rig::flip(const std::string &key) {
  edits_.clear();
  problem_.clear();
  put(key, get(key) ? 0 : 1);
  return edits_;
}

}  // namespace rig
