#include "rig.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace patch;

namespace rig {

static const std::string NOTHING = "Nothing";

// ---------------------------------------------------------------- ids
// "m3.mode" -> kind 'm', n = 2 (counted from 0), part = "mode"
struct Id {
  char kind = 0;
  int n = 0;
  std::string part;
};
static Id parse(const std::string &id) {
  Id r;
  const size_t dot = id.find('.');
  const std::string head = id.substr(0, dot);
  if (dot != std::string::npos) r.part = id.substr(dot + 1);
  if (head == "va" || head == "vb") {
    r.kind = 'v';
    r.n = head[1] - 'a';
  } else if (head.size() == 2 && std::string("jmgbc").find(head[0]) != std::string::npos && head[1] >= '1' && head[1] <= '8') {
    r.kind = head[0];
    r.n = head[1] - '1';
  }
  return r;
}
static std::string mid(char kind, int n, const char *part = "") {
  return std::string(1, kind) + (kind == 'v' ? (n ? "b" : "a") : std::to_string(n + 1)) + (*part ? "." : "") + part;
}
static std::string outKey(int m, const char *part) { return "out" + std::to_string(m + 1) + "." + part; }
static std::string modKey(int c, const char *part) { return "mod" + std::to_string(c + 1) + "." + part; }
static bool ends(const std::string &s, const char *with) {
  const std::string w = with;
  return s.size() >= w.size() && s.compare(s.size() - w.size(), w.size(), w) == 0;
}
static std::string fmt(const char *f, double v) {
  char b[32];
  std::snprintf(b, sizeof b, f, v);
  return b;
}

// ---------------------------------------------------------------- the settings
Rig::Rig() {
  patchio::forEachField(s_, [&](const char *name, const patchio::Field &fd) { index_.emplace(name, fd); });
}
void Rig::clear() { s_.defaults(); }

bool Rig::load(const std::string &key, const std::string &value) {
  const auto it = index_.find(key);
  if (it == index_.end()) return false;  // a newer firmware: this app doesn't know it yet
  if (patchio::valueText(it->second) == value) return true;
  return patchio::set(s_, key, value);
}
void Rig::loaded() { mergeLfo(s_); }

bool Rig::put(const std::string &key, double v) {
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
  const auto it = index_.find(key);
  return it == index_.end() ? 0 : std::strtod(patchio::valueText(it->second).c_str(), nullptr);
}

// ---------------------------------------------------------------- who is connected to what
int Rig::moduleOf(int jack) const {
  if (s_.extra[jack].jackKind != (uint8_t)JackKind::Module) return -1;
  const int m = s_.port[jack].jackMod;
  return m < NUM_OUT ? m : -1;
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
  auto trig = [&](int t) { return t == TRIG_EOR1 + m || t == TRIG_EOC1 + m || t == TRIG_HIGH1 + m; };
  auto src = [&](uint8_t v) { return v == (uint8_t)ModSrc::Mod1 + m; };
  for (const ModRoute &c : s_.mods)
    if (c.dst != m && src((uint8_t)c.src)) return true;
  for (int k = 0; k < NUM_OUT; k++) {
    const OutCfg &o = s_.out[k];
    if (k == m || o.mode == OutMode::Off) continue;
    if (usesTrigger(o.mode) && trig(o.trigger)) return true;
    if ((o.mode == OutMode::LfoGated || o.mode == OutMode::Envelope) && trig(s_.port[k].retrig - 1)) return true;
    if (o.mode == OutMode::Logic) {
      const RhythmCfg &r = s_.rhythm[k];
      if (r.op == (uint8_t)rhythm::Op::Compare ? r.inB % NUM_OUT == m : trig(r.inB)) return true;
    }
  }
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
  auto ok = [&](int m) { return s_.out[m].mode == OutMode::Off && !usedInside(m); };
  if (ok(best)) return best;
  for (int m = NUM_OUT - 1; m >= 0; m--)  // from the end: the first jacks are the ones you use first
    if (ok(m)) return m;
  return -1;
}

// ---------------------------------------------------------------- names
static const char *modeName(OutMode m) { return m == OutMode::Off ? "Empty" : OUT_MODE_NAMES[(int)m]; }

std::string Rig::moduleName(int m) const {
  const auto js = jacksOf(m);
  const bool own = std::find(js.begin(), js.end(), m) != js.end();
  return (own ? "CV " + std::to_string(m + 1) : js.empty() ? "Module " + std::to_string(m + 1) : "CV " + std::to_string(js[0] + 1)) + " " +
         modeName(s_.out[m].mode);
}
std::string Rig::jackText(int j) const {
  const int m = moduleOf(j), x = s_.extra[j].jackSrc;
  if (m >= 0) return s_.out[m].mode == OutMode::Off ? NOTHING : modeName(s_.out[m].mode);
  switch ((JackKind)s_.extra[j].jackKind) {
    case JackKind::Gate: return x < TRIG_COUNT ? TRIG_NAMES[x] : NOTHING;
    case JackKind::Value: return x < (int)ModSrc::COUNT ? MOD_SRC_NAMES[x] : NOTHING;
    case JackKind::VoctCopy: return x & 1 ? "Copy of V/oct B" : "Copy of V/oct A";
    case JackKind::Samples: return "Samples";
    default: return NOTHING;
  }
}
// "CV 1 Envelope, CV 2 Envelope": the modules that listen to this gate or button
std::string Rig::starts(int trig) const {
  std::string r;
  for (int m = 0; m < NUM_OUT; m++)
    if (usesTrigger(s_.out[m].mode) && s_.out[m].trigger == trig) r += (r.empty() ? "" : ", ") + moduleName(m);
  return r;
}
static const char *paramName(OutMode m, ModParam p) {
  if (p == ModParam::Offset && (followsInput(m) || m == OutMode::SampleHold)) return "Signal";
  if (p == ModParam::Rate && m == OutMode::Wobble) return "Speed";
  if (p == ModParam::Fixed) return "Voltage";
  return MOD_PARAM_NAMES[(int)p];
}
// What a cable can move, the usual one first
static std::vector<ModParam> paramsOf(OutMode m) {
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
struct Amount {
  const char *unit;
  double max, start;
};
static Amount amountOf(OutMode m, ModParam p) {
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
  const auto it = index_.find(key);
  if (it == index_.end()) return {0, 1, 1, false};
  const patchio::Field &fd = it->second;
  Range r{fd.min, fd.max, 1, false};
  const int n = key.size() > 3 && key[3] >= '1' && key[3] <= '8' ? key[3] - '1' : 0;  // "out3...", "mod3..."
  const OutMode m = s_.out[n].mode;
  if (ends(key, "_ms")) return {1, 10000, 1, true};
  if (key.rfind("mod", 0) == 0 && ends(key, ".amount")) {
    const ModRoute &c = s_.mods[n];
    const Amount a = amountOf(s_.out[c.dst & 7].mode, c.param);
    return {-a.max, a.max, a.max >= 100 ? a.max / 100 : a.max <= 1 ? 1 / 1200.0 : 0.05, false};
  }
  if (key == "midi.glide") return {0, 1000, 5, false};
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
  const auto it = index_.find(key);
  if (it == index_.end()) return "";
  const patchio::Field &fd = it->second;
  const double v = get(key);
  const int i = (int)v;
  if (fd.names) {
    if (fd.names == TRIG_NAMES && i == TRIG_NONE) return NOTHING;
    if (fd.names == RETRIG_NAMES && (i == 0 || i == TRIG_NONE + 1)) return NOTHING;
    return fd.names[i];
  }
  if (key == "midi.channel") return i ? std::to_string(i) : "All";
  if (key == "midi.voices") return i == 1 ? "One key" : i == 2 ? "Low and high key" : i == 3 ? "Two in turn" : "Four in turn";
  if (ends(key, ".qscale")) return i ? scale::SCALE_NAMES[i - 1] : QSCALE_FIRST;
  const int n = key.size() > 3 && key[3] >= '1' && key[3] <= '8' ? key[3] - '1' : 0;
  if (ends(key, "_ms") || key == "midi.glide") return key == "midi.glide" && v == 0 ? "Off" : msText(v);
  if (key.rfind("mod", 0) == 0 && ends(key, ".amount")) {
    const ModRoute &c = s_.mods[n];
    const std::string unit = amountOf(s_.out[c.dst & 7].mode, c.param).unit;
    return (unit == "ct" ? fmt("%+.0f ", v * 1200) : fmt(unit == "V" || unit == "Hz" ? "%+.2f " : "%+.0f ", v)) + unit;
  }
  if (fd.type == patchio::Field::U8 && fd.max == 1) return i ? "On" : "Off";
  if (fd.type == patchio::Field::F32) {
    if (key == "clock.bpm") return fmt("%.0f BPM", v);
    if (ends(key, ".rate")) return fmt(v < 10 ? "%.2f Hz" : "%.1f Hz", v);
    if (ends(key, ".depth")) return v < 0.1 ? "± " + fmt("%.0f ct", v * 1200) : "± " + fmt("%.2f V", v);
    if (fd.max <= 1) return fmt("%.0f %%", v * 100);
    return fmt("%.2f V", v);
  }
  if (fd.min < 0) return fmt("%+.0f", v);  // semitones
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

std::vector<Tile> Rig::grid(const std::string &section) {
  std::vector<Tile> t;
  auto add = [&](const std::string &id, const std::string &title, const std::string &value, const std::string &sub, bool on) {
    Tile x;
    x.id = id, x.title = title, x.value = value, x.sub = sub, x.on = on;
    t.push_back(x);
  };
  if (section == "jacks") {
    for (int o = 0; o < 2; o++) {
      const int m = voctModule(s_.voct[o]);
      add(mid('v', o), o ? "V/oct B" : "V/oct A", m >= 0 ? moduleName(m) : VOCT_FUNC_NAMES[(int)s_.voct[o]], "", s_.voct[o] != VoctFunc::Drift);
    }
    for (int j = 0; j < NUM_OUT; j++) {
      const int m = moduleOf(j);
      std::string sub;
      if (m >= 0 && usesTrigger(s_.out[m].mode) && s_.out[m].trigger != TRIG_NONE) sub = TRIG_NAMES[s_.out[m].trigger];
      else if (m >= 0 && m != j && s_.out[m].mode != OutMode::Off) sub = "Module " + std::to_string(m + 1);
      const std::string v = jackText(j);
      add(mid('j', j), "CV " + std::to_string(j + 1), v, sub, v != NOTHING);
      if (v == NOTHING) t.back().then = mid('j', j, "mode");
    }
  } else if (section == "modules") {
    for (int m = 0; m < NUM_OUT; m++) {
      const bool on = s_.out[m].mode != OutMode::Off;
      std::string to;
      for (int o = 0; o < 2; o++)
        if (voctModule(s_.voct[o]) == m) to += std::string(to.empty() ? "" : ", ") + (o ? "V/oct B" : "V/oct A");
      for (int j : jacksOf(m)) to += (to.empty() ? "CV " : ", CV ") + std::to_string(j + 1);
      if (to.empty() && used(m, -1)) to = "another module";
      add(mid('m', m), "Module " + std::to_string(m + 1), modeName(s_.out[m].mode), !on ? "" : to.empty() ? "Goes nowhere yet" : "To " + to, on);
      if (!on) t.back().then = mid('m', m, "mode");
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
  } else if (section == "play") {
    t = {setting("clock.bpm", "Tempo"),          setting("clock.source", "Clock"),
         setting("scale.key", "Key"),            setting("scale.type", "Scale"),
         setting("midi.channel", "MIDI channel"), setting("midi.voices", "MIDI keys"),
         setting("midi.glide", "Glide"),         setting("midi.bend", "Pitch bend"),
         setting("seq.transpose", "Transpose sequence"), setting("seq.direction", "Sequence direction")};
  }
  return t;
}

void Rig::moduleTiles(int m, std::vector<Tile> &t) {
  const OutCfg &o = s_.out[m];
  auto set = [&](const char *part, const char *title) { t.push_back(setting(outKey(m, part), title)); };
  if (o.mode == OutMode::Off) return;
  const bool logic = o.mode == OutMode::Logic, cmp = logic && s_.rhythm[m].op == (uint8_t)rhythm::Op::Compare;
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
      if (s_.extra[m].qscale) set("qkey", "Key");
      break;
    case OutMode::Wobble: set("wobble", "Type"), set("depth", "Depth"), set("rate", "Speed"); break;
    case OutMode::Logic:
      if (cmp) set("inb", "Module"), t.back().value = moduleName(s_.rhythm[m].inB % NUM_OUT), set("cmp_level", "Above");
      else if (s_.rhythm[m].op <= (uint8_t)rhythm::Op::Nor) set("inb", "Input B");
      if (s_.rhythm[m].op == (uint8_t)rhythm::Op::Bernoulli || s_.rhythm[m].op == (uint8_t)rhythm::Op::BernoulliInv) set("chance", "Chance");
      break;
    default: break;
  }
  if (usesDiv(o)) set("div", "Note length");
  if (swings(o.mode)) set("depth", "Depth"), set("offset", "Offset");
  if (o.mode == OutMode::Euclid || o.mode == OutMode::Drums) set("chance", "Chance"), set("ratchet", "Repeats");
  // the cables that come in
  int free = -1;
  for (int c = 0; c < NUM_MODS; c++) {
    const ModRoute &r = s_.mods[c];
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
    special(Tile::Pick, "plays", "Plays", m >= 0 && s_.out[m].mode != OutMode::Off ? "Module " + std::to_string(m + 1) : jackText(d.n));
  } else if (d.kind == 'm') {
    special(Tile::Pick, "mode", "Function", modeName(s_.out[d.n].mode));
    if (s_.out[d.n].mode == OutMode::Off) return t;
    std::string to;
    for (const Choice &c : choices(mid('m', d.n, "to")))
      if (c.on) to += (to.empty() ? "" : ", ") + c.text;
    special(Tile::Several, "to", "Goes to", to.empty() ? NOTHING : to);
    moduleTiles(d.n, t);
  } else if (d.kind == 'v') {
    const VoctFunc f = s_.voct[d.n];
    const int m = voctModule(f);
    special(Tile::Pick, "plays", "Plays", m >= 0 ? moduleName(m) : VOCT_FUNC_NAMES[(int)f]);
    if (voctVoice(f) >= 0)
      for (auto k : {std::make_pair("midi.voices", "MIDI keys"), std::make_pair("midi.channel", "MIDI channel"),
                     std::make_pair("midi.glide", "Glide"), std::make_pair("midi.bend", "Pitch bend")})
        t.push_back(setting(k.first, k.second));
    if (voctSeq(f, d.n)) {
      const std::string q = voctSeq(f, d.n) == 2 && s_.seq2.on ? "seq2." : "seq.";
      t.push_back(setting(q + "steps", "Steps"));
      t.push_back(setting(q + "div", "Step length"));
      t.push_back(setting(q + "gate", "Gate length (%)"));
      t.push_back(setting(q + "direction", "Direction"));
      t.push_back(setting(q + "transpose", "Transpose"));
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
    const ModRoute &c = s_.mods[d.n];
    special(Tile::Pick, "src", "From", c.src == ModSrc::Off ? NOTHING : valueName(modKey(d.n, "src")));
    if (c.src == ModSrc::Off) return t;
    if (c.src == ModSrc::Cc) t.push_back(setting(modKey(d.n, "cc"), "CC number"));
    special(Tile::Pick, "param", "Moves", paramName(s_.out[c.dst & 7].mode, c.param));
    t.push_back(setting(modKey(d.n, "amount"), "Amount"));
  }
  return t;
}

std::string Rig::title(const std::string &id) {
  const Id d = parse(id);
  const std::string n = std::to_string(d.n + 1);
  std::string who;
  switch (d.kind) {
    case 'j': who = "CV " + n; break;
    case 'm': who = "Module " + n; break;
    case 'g': who = "Gate " + n; break;
    case 'b': who = "Button " + n; break;
    case 'v': who = d.n ? "V/oct B" : "V/oct A"; break;
    case 'c': who = "Cable to " + moduleName(s_.mods[d.n].dst & 7); break;
    default: break;
  }
  if (d.kind) {
    if (d.part == "starts") return who + " starts";
    if (d.part == "to") return who + " goes to";
    if (d.part == "add") return "New cable from";
    if (d.part == "plays") return who + " plays";
    if (d.part == "mode") return who + ": function";
    if (d.part == "src") return "Cable from";
    if (d.part == "param") return "Cable moves";
    return who;
  }
  // a setting: the name its tile has
  std::vector<Tile> all = grid("play");
  for (const char *seq : {"seq", "seq2"})
    for (auto k : {std::make_pair("steps", "Steps"), std::make_pair("div", "Step length"), std::make_pair("gate", "Gate length (%)"),
                   std::make_pair("direction", "Direction"), std::make_pair("transpose", "Transpose")})
      if (id == std::string(seq) + "." + k.first) return k.second;
  const int m = id.size() > 3 ? id[3] - '1' : -1;
  if (id.rfind("out", 0) == 0 && m >= 0 && m < NUM_OUT) {
    all.clear();
    moduleTiles(m, all);
    who = moduleName(m) + ": ";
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
  auto add = [&](const char *group, int t, const std::string &name = "") { r.push_back({t, name.empty() ? TRIG_NAMES[t] : name, "", group}); };
  add("Keys", TRIG_NONE, NOTHING);
  for (int t : {TRIG_VOCTA, TRIG_VOCTB, TRIG_MIDI_ANY, TRIG_MIDI1, TRIG_MIDI2, TRIG_MIDI3, TRIG_MIDI4}) add("Keys", t);
  for (int i = 0; i < 8; i++) add("Gates", i);
  for (int i = 0; i < 8; i++) add("Buttons", TRIG_BTN1 + i);
  for (int t : {TRIG_CLOCK, TRIG_DOWNBEAT, TRIG_SEQ, TRIG_SEQ2}) add("Clock", t);
  for (int i = 0; i < TRIG_MIDI3 - TRIG_CLKDIV1; i++) add("Clock", TRIG_CLKDIV1 + i);
  for (int m = 0; m < NUM_OUT; m++) {
    if (m == self || s_.out[m].mode == OutMode::Off) continue;
    add("Modules", TRIG_HIGH1 + m, moduleName(m) + " high");
    if (outputChoices(s_.out[m].mode) & 0b1000) add("Modules", TRIG_EOC1 + m, moduleName(m) + " ends");
  }
  for (int i = 0; i < 8; i++) add("Drums", TRIG_DSEQ1 + i);
  add("Drums", TRIG_AUDIO_L), add("Drums", TRIG_AUDIO_R);
  if (now >= 0 && now < TRIG_COUNT) keepCurrent(r, now, TRIG_NAMES[now]);
  return r;
}

std::vector<Choice> Rig::sources(int now, int self) const {
  std::vector<Choice> r;
  auto add = [&](const char *group, ModSrc v, const std::string &name = "") {
    r.push_back({(int)v, name.empty() ? MOD_SRC_NAMES[(int)v] : name, "", group});
  };
  using S = ModSrc;
  add("Keys", S::Off, NOTHING);
  for (S v : {S::ModWheel, S::Bend, S::Vel1, S::Vel2, S::PitchMidi1, S::PitchMidi2, S::Cc}) add("Keys", v);
  for (int m = 0; m < NUM_OUT; m++)
    if (m != self && s_.out[m].mode != OutMode::Off) add("Modules", (S)((int)S::Mod1 + m), moduleName(m));
  for (int i = 0; i < 8; i++) add("Gates", (S)((int)S::Gate1 + i));
  for (int i = 0; i < 8; i++) add("Buttons", (S)((int)S::Btn1 + i));
  for (S v : {S::PitchSeq1, S::PitchSeq2, S::AudioL, S::AudioR}) add("Other", v);
  if (now >= 0 && now < (int)S::COUNT) keepCurrent(r, now, MOD_SRC_NAMES[now]);
  return r;
}

std::vector<Choice> Rig::choices(const std::string &id) {
  const Id d = parse(id);
  std::vector<Choice> r;
  if (d.kind == 'j' && d.part == "mode") {
    const int m = moduleOf(d.n);
    return modes(m >= 0 ? (int)s_.out[m].mode : s_.extra[d.n].jackKind ? -1 : 0);
  }
  if (d.kind == 'm' && d.part == "mode") return modes((int)s_.out[d.n].mode);
  if (d.kind == 'j' && d.part == "plays") {  // value = 1000 x JackKind + which one
    const int kind = s_.extra[d.n].jackKind, now = kind * 1000 + (kind ? s_.extra[d.n].jackSrc : s_.port[d.n].jackMod);
    r.push_back({JACK_NOTHING, NOTHING, "", ""});
    for (int m = 0; m < NUM_OUT; m++)
      if (s_.out[m].mode != OutMode::Off) r.push_back({m, "Module " + std::to_string(m + 1), modeName(s_.out[m].mode), ""});
    r.push_back({(int)JackKind::VoctCopy * 1000, "Copy of V/oct A", "", ""});
    r.push_back({(int)JackKind::VoctCopy * 1000 + 1, "Copy of V/oct B", "", ""});
    if (jackText(d.n) == NOTHING) r[0].on = true;
    else keepCurrent(r, now, jackText(d.n));
    return r;
  }
  if (d.kind == 'v' && d.part == "plays") {
    using F = VoctFunc;
    for (F f : {F::Voice1, F::Voice2, F::Voice3, F::Voice4}) r.push_back({(int)f, VOCT_FUNC_NAMES[(int)f], "", ""});
    for (F f : {F::Seq1, F::Seq2, F::Samples, F::Drift}) r.push_back({(int)f, VOCT_FUNC_NAMES[(int)f], f == F::Drift ? "Holds one pitch" : "", ""});
    for (int m = 0; m < NUM_OUT; m++)
      if (s_.out[m].mode != OutMode::Off) r.push_back({(int)F::Mod1 + m, "Module " + std::to_string(m + 1), modeName(s_.out[m].mode), ""});
    keepCurrent(r, (int)s_.voct[d.n], VOCT_FUNC_NAMES[(int)s_.voct[d.n]]);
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
    for (int m = 0; m < NUM_OUT; m++) {
      if (!usesTrigger(s_.out[m].mode) || s_.out[m].mode == OutMode::MidiPitch) continue;
      const int t = s_.out[m].trigger;
      r.push_back({m, moduleName(m), t == trig || t == TRIG_NONE ? "" : std::string("Now: ") + TRIG_NAMES[t], "", t == trig});
    }
    return r;
  }
  if (d.kind == 'm' && d.part == "add") return sources(0, d.n);
  if (d.kind == 'c' && d.part == "src") return sources((int)s_.mods[d.n].src, s_.mods[d.n].dst);
  if (d.kind == 'c' && d.part == "param") {
    const ModRoute &c = s_.mods[d.n];
    const OutMode m = s_.out[c.dst & 7].mode;
    for (ModParam p : paramsOf(m)) r.push_back({(int)p, paramName(m, p), "", ""});
    keepCurrent(r, (int)c.param, paramName(m, c.param));
    return r;
  }
  // a setting of the firmware
  const auto it = index_.find(id);
  if (it == index_.end()) return r;
  const patchio::Field &fd = it->second;
  const int now = (int)get(id), m = id.rfind("out", 0) == 0 ? id[3] - '1' : -1;
  if (m >= 0 && ends(id, ".gate") && s_.out[m].mode == OutMode::MidiPitch) {
    for (int t : {TRIG_MIDI1, TRIG_MIDI2, TRIG_MIDI3, TRIG_MIDI4}) r.push_back({t, TRIG_NAMES[t], "", ""});
    keepCurrent(r, now, TRIG_NAMES[now]);
    return r;
  }
  if (m >= 0 && ends(id, ".inb") && s_.rhythm[m].op == (uint8_t)rhythm::Op::Compare) {
    for (int k = 0; k < NUM_OUT; k++) r.push_back({k, moduleName(k), "", "", now % NUM_OUT == k});
    return r;
  }
  if (fd.names == TRIG_NAMES) return triggers(now, m);
  if (fd.names == RETRIG_NAMES) {  // the same list, one further
    r = triggers(now ? now - 1 : TRIG_NONE, m);
    for (Choice &c : r) c.value++;
    return r;
  }
  if (ends(id, ".output"))
    for (int k = 0; k < (int)JackOut::COUNT; k++)
      if (outputChoices(s_.out[m].mode) >> k & 1) r.push_back({k, JACK_OUT_NAMES[k], "", "", k == now});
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
  const OutMode was = s_.out[m].mode;
  if (was == mode) return;
  put(outKey(m, "mode"), (int)mode);
  int trig = s_.out[m].trigger;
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
  if (!(outputChoices(mode) >> s_.extra[m].output & 1)) put(outKey(m, "output"), 0);
  // cables to a knob it doesn't have any more
  const auto ps = paramsOf(mode);
  for (int c = 0; c < NUM_MODS; c++)
    if (s_.mods[c].src != ModSrc::Off && s_.mods[c].dst == m && (mode == OutMode::Off || std::find(ps.begin(), ps.end(), s_.mods[c].param) == ps.end()))
      put(modKey(c, "src"), 0);
}

Edits Rig::choose(const std::string &id, int v) {
  edits_.clear();
  problem_.clear();
  const Id d = parse(id);
  auto plug = [&](int j, int m) { put(outKey(j, "jackkind"), 0), put(outKey(j, "jackout"), 0), put(outKey(j, "jack"), m); };
  if ((d.kind == 'j' || d.kind == 'm') && d.part == "mode") {
    if (v < 0 || v >= (int)OutMode::COUNT || v == (int)OutMode::Lfo) return {};
    if (d.kind == 'm') {
      setMode(d.n, (OutMode)v);
      return edits_;
    }
    int m = moduleOf(d.n);
    if (m >= 0 && (int)s_.out[m].mode == v) return {};
    if (!v) {  // unplug, and clear the module when nothing else needs it
      if (m >= 0 && !used(m, d.n)) setMode(m, OutMode::Off);
      plug(d.n, JACK_NOTHING);
      return edits_;
    }
    // Another jack or module needs this one as it is: then the jack gets a module of its own
    if (m < 0 || used(m, d.n)) m = freeModule(d.n);
    if (m < 0) {
      problem_ = "All 8 modules are in use. Empty one first";
      return {};
    }
    if (s_.out[m].mode == OutMode::Off)
      for (int j : jacksOf(m))
        if (j != d.n) plug(j, JACK_NOTHING);  // else that jack would start to play it too
    setMode(m, (OutMode)v);
    if (moduleOf(d.n) != m) plug(d.n, m);
  } else if (d.kind == 'j' && d.part == "plays") {
    if (v < 1000) plug(d.n, v);
    else put(outKey(d.n, "jackkind"), v / 1000), put(outKey(d.n, "jacksrc"), v % 1000);
  } else if (d.kind == 'v' && d.part == "plays") {
    put(d.n ? "voct.b" : "voct.a", v);
    if (v == (int)VoctFunc::Seq2 && !s_.seq2.on && !s_.seq.source) put("seq2.on", 1);
    const int voice = voctVoice((VoctFunc)v);
    if (voice == 1 && s_.midi.voices < 2) put("midi.voices", 2);
    if (voice >= 2) put("midi.voices", 4);
  } else if (d.kind == 'm' && d.part == "to") {
    if (v >= NUM_OUT) {
      const bool on = voctModule(s_.voct[v - NUM_OUT]) == d.n;
      put(v == NUM_OUT ? "voct.a" : "voct.b", on ? (int)VoctFunc::Voice1 + v - NUM_OUT : (int)VoctFunc::Mod1 + d.n);
    } else if (v >= 0) {
      plug(v, moduleOf(v) == d.n ? JACK_NOTHING : d.n);
    }
  } else if ((d.kind == 'g' || d.kind == 'b') && d.part == "starts") {
    if (v < 0 || v >= NUM_OUT) return {};
    const int trig = d.kind == 'g' ? d.n : TRIG_BTN1 + d.n;
    put(outKey(v, "gate"), s_.out[v].trigger == trig ? TRIG_NONE : trig);
  } else if (d.kind == 'm' && d.part == "add") {
    if (!v) return {};
    for (int c = 0; c < NUM_MODS; c++) {
      if (s_.mods[c].src != ModSrc::Off) continue;
      const ModParam p = paramsOf(s_.out[d.n].mode)[0];
      put(modKey(c, "to"), d.n), put(modKey(c, "param"), (int)p), put(modKey(c, "amount"), amountOf(s_.out[d.n].mode, p).start);
      put(modKey(c, "src"), v);
      return edits_;
    }
    problem_ = "All 8 cables are in use";
  } else if (d.kind == 'c' && d.part == "src") {
    put(modKey(d.n, "src"), v);
  } else if (d.kind == 'c' && d.part == "param") {
    put(modKey(d.n, "param"), v);
    put(modKey(d.n, "amount"), amountOf(s_.out[s_.mods[d.n].dst & 7].mode, (ModParam)v).start);  // another unit
  } else if (!d.kind) {
    put(id, v);
  }
  return edits_;
}
Edits Rig::flip(const std::string &key) {
  edits_.clear();
  put(key, get(key) ? 0 : 1);
  return edits_;
}

}  // namespace rig
