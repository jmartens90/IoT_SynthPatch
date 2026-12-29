// What goes in and comes out of a block of the board, and what each cable does there (with Advanced on).
//
// When you connect two blocks, connect() in rig_board.cpp picks the usual thing: the first cable into a
// sequencer makes it run. Here you can choose something else. Every cable has two ends:
//   "in:seq.run"   what this cable does in the block it goes into:  Run, Reset, Next bank...
//   "out:j2"       what it takes out of the block it comes from:    the gate or the pitch
// The rest of the id is the id of the cable, see cables().
//
// The second half of this file is about the 8 sounds of the Samples block: "p1".."p8".
#include <algorithm>

#include "rig.h"
#include "rig_id.h"

using namespace patch;

namespace rig {

static std::string outKey(int m, const char *part) { return "out" + std::to_string(m + 1) + "." + part; }
static std::string modKey(int c, const char *part) { return "mod" + std::to_string(c + 1) + "." + part; }
static std::string padKey(int p, const char *part) { return "pad" + std::to_string(p + 1) + "." + part; }

// The places of a sequencer where a trigger can go in
struct Way {
  const char *key, *name, *about;
};
static constexpr Way SEQ_IN[] = {{"run", "Run", "Plays while it is on"},
                                 {"reset", "Reset", "Back to step 1"},
                                 {"dir_in", "Reverse", "Backwards while on"},
                                 {"next", "Next bank", "One bank further"},
                                 {"prev", "Previous bank", "One bank back"}};
// The values of a choice. Into a module: these three, or PARAM + what the cable moves
enum { TRIGGER, SECOND, RESTART, PARAM = 100 };
// Out of Keys or a sequencer
enum { GATE, PITCH, VELOCITY };

static bool isIn(const std::string &id) { return id.rfind("in:", 0) == 0; }
bool isPort(const std::string &id) { return isIn(id) || id.rfind("out:", 0) == 0; }

bool Rig::findCable(const std::string &port, Cable &c) {
  const std::string id = port.substr(port.find(':') + 1);
  for (const Cable &x : cables())
    if (x.id == id) return c = x, true;
  return false;
}
// A trigger setting. The one of Restart counts from 1, because 0 is "off" there
int Rig::trigOf(const std::string &key) const {
  if (key.rfind("join", 0) == 0) return s_.join[std::atoi(key.c_str() + 4) - 1].src;
  const int v = (int)get(key);
  return ends(key, ".retrig") ? (v ? v - 1 : TRIG_NONE) : v;
}
void Rig::putTrig(const std::string &key, int t) {
  if (key.rfind("join", 0) == 0) s_.join[std::atoi(key.c_str() + 4) - 1].src = t, putText("joins");
  else put(key, ends(key, ".retrig") ? (t == TRIG_NONE ? 0 : t + 1) : t);
}
static bool isTrigKey(const std::string &cable) { return cable.find('.') != std::string::npos && !(cable.rfind("pad", 0) == 0 && ends(cable, "_in")); }

// What this cable carries now. A module can always be a trigger too: "on" is then the upper half of its voltage
Rig::Signal Rig::carries(const Cable &c) const {
  Signal s = signal(c.from);
  if (c.from[0] == 'm') s.trig = trigHigh(numOf(c.from) - 1);
  const Id d = parse(c.id);
  if (isTrigKey(c.id)) s.trig = trigOf(c.id);
  else if (d.kind == 'c') s.src = (int)s_.route(d.n).src;
  else if (!d.kind) s.src = (int)get(c.id);
  return s;
}

// ---------------------------------------------------------------- the end that goes in
std::vector<Choice> Rig::inChoices(const Cable &c) {
  std::vector<Choice> r;
  const Signal s = carries(c);
  const std::string at = inputOf(c.id);
  if (c.to[0] == 'q') {
    for (int i = 0; i < 5; i++) r.push_back({i, SEQ_IN[i].name, SEQ_IN[i].about, "", ends(at, std::string(".") + SEQ_IN[i].key)});
  } else if (c.to[0] == 'm') {
    const int m = numOf(c.to) - 1;
    const OutMode mode = s_.module(m).mode;
    const uint8_t op = s_.rhythmOf(m).op;
    const bool logic = mode == OutMode::Logic;
    auto trig = [&](int v, const char *key, const char *name, const char *about) { r.push_back({v, name, about, "", at == outKey(m, key)}); };
    if (s.trig != TRIG_NONE && usesTrigger(mode) && !(logic && op == (uint8_t)rhythm::Op::Compare) && (mode != OutMode::MidiPitch || c.from[0] == 'k')) {
      trig(TRIGGER, "gate", logic ? "Input A" : "Trigger", logic ? "" : mode == OutMode::MidiPitch ? "Whose note it plays" : "Starts it");
      if (logic && op <= (uint8_t)rhythm::Op::Nor) trig(SECOND, "inb", "Input B", "");
      if (mode == OutMode::Envelope || mode == OutMode::LfoGated) trig(RESTART, "retrig", "Restart", "Starts it again, also when it is on");
    }
    const Id d = parse(c.id);
    if (s.src)
      for (ModParam p : paramsOf(mode)) r.push_back({PARAM + (int)p, paramName(mode, p), "Moves it up and down", "", d.kind == 'c' && s_.route(d.n).param == p});
  } else if (c.to == "sm") {  // value = 10 x pad + 0: plays it, 1..4: moves one of its settings
    static const char *const NAMES[] = {"Play it", "Pitch", "Length", "Decay", "Distortion"};
    for (int p = 0; p < NUM_PADS; p++) {
      if (!s_.pads[p].file[0]) continue;
      const std::string group = std::to_string(p + 1) + " " + s_.pads[p].file;
      if (s.trig != TRIG_NONE) r.push_back({p * 10, NAMES[0], "", group, at == padKey(p, "trig")});
      for (int n = 0; s.src && n < PAD_INS; n++)
        r.push_back({p * 10 + 1 + n, NAMES[1 + n], "Moves it up and down", group, c.id == padKey(p, PAD_IN_KEYS[n]) + "_in"});
    }
  }
  return r;
}

void Rig::chooseIn(const Cable &c, int v) {
  const Signal s = carries(c);
  const Id d = parse(c.id);
  // To another trigger input, next to what is there. An older module has room for one cable: then they change places
  auto trigger = [&](const std::string &key) {
    if (key == inputOf(c.id)) return;
    if (manyCables_) {
      const JoinCfg none{};
      const bool extra = c.id.rfind("join", 0) == 0;
      const JoinCfg old = extra ? s_.join[std::atoi(c.id.c_str() + 4) - 1] : none;
      if (extra) drop(c.id);  // makes room
      const bool done = addTrig(key, s.trig);
      if (done && !extra) drop(c.id);
      if (!done && extra) s_.join[std::atoi(c.id.c_str() + 4) - 1] = old, putText("joins");
      return;
    }
    if (!isTrigKey(c.id)) drop(c.id);
    else putTrig(c.id, trigOf(key));
    putTrig(key, s.trig);
  };
  if (c.to[0] == 'q') {
    if (v >= 0 && v < 5) trigger((c.to == "q2" ? "seq2." : "seq.") + std::string(SEQ_IN[v].key));
  } else if (c.to[0] == 'm') {
    const int m = numOf(c.to) - 1;
    const OutMode mode = s_.module(m).mode;
    if (v < PARAM) return trigger(outKey(m, v == SECOND ? "inb" : v == RESTART ? "retrig" : "gate"));
    const ModParam p = (ModParam)(v - PARAM);
    if (d.kind != 'c') {
      if (addCable(c.from, s.src, m, p, amountOf(mode, p).start)) drop(c.id);
      return;
    }
    if (s_.route(d.n).param == p) return;
    for (int k = 0; k < routes_; k++)
      if (const ModRoute &x = s_.route(k); x.src == s_.route(d.n).src && x.dst == m && x.param == p) {
        problem_ = "There is a cable that does that already";
        return;
      }
    // Random holds its signal when it has one, and makes random voltages when it has none
    if (mode == OutMode::SampleHold && s_.route(d.n).param == ModParam::Offset && s_.module(m).depth == 0) put(outKey(m, "depth"), 2.5);
    if (mode == OutMode::SampleHold && p == ModParam::Offset) put(outKey(m, "depth"), 0);
    put(modKey(d.n, "param"), (int)p), put(modKey(d.n, "amount"), amountOf(mode, p).start);
  } else if (c.to == "sm") {
    const int p = v / 10, n = v % 10 - 1;
    if (v < 0 || p >= NUM_PADS || n >= PAD_INS) return;
    if (n < 0) return trigger(padKey(p, "trig"));
    const std::string key = padKey(p, PAD_IN_KEYS[n]) + "_in";
    if (key == c.id) return;
    drop(c.id);
    put(key, s.src);
  }
}

// ---------------------------------------------------------------- the end that comes out
std::vector<Choice> Rig::outChoices(const Cable &c) {
  std::vector<Choice> r;
  const char from = c.from[0];
  const Id d = parse(c.id);
  const Signal s = carries(c);
  if (d.kind == 'v') return {{0, c.from == "sm" ? "Sound" : "Pitch", "", "", true}};
  if (from == 'm') {
    const int m = numOf(c.from) - 1;
    const uint8_t can = outputChoices(s_.module(m).mode);
    if (d.kind == 'j') {
      for (int k = 0; k < (int)JackOut::COUNT; k++)
        if (can >> k & 1) r.push_back({k, JACK_OUT_NAMES[k], "", "", s_.port[d.n].jackOut == k});
    } else if (isTrigKey(c.id)) {
      r.push_back({trigHigh(m), "On or off", "On in the upper half of its voltage", "", s.trig == trigHigh(m)});
      if (can & 0b0100) r.push_back({trigEor(m), JACK_OUT_NAMES[2], "", "", s.trig == trigEor(m)});
      if (can & 0b1000) r.push_back({trigEoc(m), JACK_OUT_NAMES[3], "", "", s.trig == trigEoc(m)});
    } else {
      r.push_back({0, "Voltage", "", "", true});
    }
  } else if (from == 'k' || from == 'q') {
    const Signal whole = signal(c.from);
    // where the cable goes decides what it can be there
    const bool jack = d.kind == 'j', trigger = isTrigKey(c.id);
    const bool mod = c.to[0] == 'm';
    const OutMode mode = mod ? s_.module(numOf(c.to) - 1).mode : OutMode::Off;
    bool gate = trigger, value = !trigger;
    if (jack) gate = value = true;
    if (mod) gate = gate || (usesTrigger(mode) && mode != OutMode::MidiPitch), value = mode != OutMode::MidiPitch;
    int now = trigger ? GATE : isPitch((ModSrc)s.src) ? PITCH : VELOCITY;
    if (jack) {
      const auto kind = (JackKind)s_.extra[d.n].jackKind;
      now = kind == JackKind::Gate ? GATE : kind == JackKind::VoctCopy || isPitch((ModSrc)s_.extra[d.n].jackSrc) ? PITCH : VELOCITY;
    }
    if (gate) r.push_back({GATE, "Gate", from == 'k' ? "On while the key is down" : "On for each note", "", now == GATE});
    if (value) r.push_back({PITCH, "Pitch", "The note, as a voltage", "", now == PITCH});
    if (value && whole.vel) r.push_back({VELOCITY, "Velocity", "How hard you play", "", now == VELOCITY});
  }
  return r;
}

void Rig::chooseOut(const Cable &c, int v) {
  const Id d = parse(c.id);
  const Signal s = signal(c.from);
  if (c.from[0] == 'm') {
    if (d.kind == 'j') put(outKey(d.n, "jackout"), v);
    else if (isTrigKey(c.id)) putTrig(c.id, v);
    return;
  }
  const int src = v == VELOCITY ? s.vel : s.src;
  if (d.kind == 'j') {
    put(outKey(d.n, "jackkind"), (int)(v == GATE ? JackKind::Gate : JackKind::Value));
    put(outKey(d.n, "jacksrc"), v == GATE ? s.trig : src);
  } else if (isTrigKey(c.id)) {
    if (v == GATE || c.to[0] != 'm') return;
    const int m = numOf(c.to) - 1;
    const ModParam p = paramsOf(s_.module(m).mode)[0];
    if (addCable(c.from, src, m, p, amountOf(s_.module(m).mode, p).start)) drop(c.id);
  } else if (v != GATE) {
    put(d.kind == 'c' ? modKey(d.n, "src") : c.id, src);
  } else if (c.to[0] == 'm') {
    const int m = numOf(c.to) - 1;
    drop(c.id);
    // Logic has two inputs: take the free one
    const bool b = s_.module(m).mode == OutMode::Logic && s_.rhythmOf(m).op <= (uint8_t)rhythm::Op::Nor && s_.module(m).trigger != TRIG_NONE;
    addTrig(outKey(m, b ? "inb" : "gate"), s.trig);
  }
}

// ---------------------------------------------------------------- for the page
// One line per cable of this block: what is at the other end, and what the cable does. Or, for one cable, a
// line for each of its two ends. (A jack and the cable in it have the same id, so say which one you mean.)
std::vector<Tile> Rig::ports(const std::string &id, bool cable) {
  std::vector<Tile> t;
  auto line = [&](const Cable &c, bool in, const std::string &title) {
    // a gate has only one thing to give: then the interesting end is the other one
    std::vector<Choice> own = in ? inChoices(c) : outChoices(c), other = in ? outChoices(c) : inChoices(c);
    const bool swap = own.empty() || (own.size() < 2 && other.size() > 1);
    const std::vector<Choice> &use = swap ? other : own;
    Tile x;
    x.kind = use.size() > 1 ? Tile::Pick : Tile::Open;  // Open here: nothing to choose
    x.id = (in != swap ? "in:" : "out:") + c.id;
    x.title = title;
    x.sub = in ? "in" : "out";
    x.tint = c.tint;
    x.value = c.tint == "clk" ? "Gate" : "Voltage";
    for (const Choice &o : use)
      if (o.on) x.value = c.to == "sm" && o.group[0] ? o.group + ": " + o.text : o.text;
    t.push_back(x);
  };
  std::vector<Cable> all = cables();
  for (const Cable &c : all)
    if (cable && c.id == id) {
      if (!outChoices(c).empty()) line(c, false, "Takes");
      if (!inChoices(c).empty()) line(c, true, "Does");
      // both lines about the same end: one is enough
      if (t.size() == 2 && t[0].id == t[1].id) t.erase(t[0].id[0] == 'i' ? t.begin() : t.begin() + 1);
      return t;
    }
  if (cable) return t;
  for (const Cable &c : all)
    if (c.to == id) line(c, true, "From " + nodeTitle(c.from));
  for (const Cable &c : all)
    if (c.from == id) line(c, false, "To " + nodeTitle(c.to));
  return t;
}

std::vector<Choice> Rig::portChoices(const std::string &id) {
  Cable c;
  if (!findCable(id, c)) return {};
  return isIn(id) ? inChoices(c) : outChoices(c);
}
std::string Rig::portTitle(const std::string &id) {
  Cable c;
  if (!findCable(id, c)) return "";
  return isIn(id) ? nodeTitle(c.from) + " into " + nodeTitle(c.to) : "Out of " + nodeTitle(c.from);
}
void Rig::choosePort(const std::string &id, int v) {
  Cable c;
  if (!findCable(id, c)) return;
  const std::vector<Choice> can = isIn(id) ? inChoices(c) : outChoices(c);
  if (std::none_of(can.begin(), can.end(), [&](const Choice &x) { return x.value == v && !x.on; })) return;
  // both blocks stay on the board, whatever happens to the cable
  if (c.from[0] != 'm') loose_.insert(c.from);
  if (isIn(id)) chooseIn(c, v);
  else chooseOut(c, v);
}

// ---------------------------------------------------------------- the sounds
void Rig::setSounds(std::vector<std::string> files, std::vector<std::string> states) {
  sounds_ = std::move(files);
  soundStates_ = std::move(states);
}
int Rig::freePad() const {
  for (int p = 0; p < NUM_PADS; p++)
    if (!s_.pads[p].file[0]) return p;
  return -1;
}

std::vector<Tile> Rig::soundTiles() {
  std::vector<Tile> t;
  for (int p = 0; p < NUM_PADS; p++) {
    const SampleCfg &c = s_.pads[p];
    Tile x;
    x.id = mid('p', p);
    x.title = "Sound " + std::to_string(p + 1);
    x.on = c.file[0] != 0;
    x.value = x.on ? c.file : "Empty";
    const std::string state = p < (int)soundStates_.size() ? soundStates_[p] : "";
    if (x.on) x.sub = !state.empty() && state != "ok" ? state : c.trigger == TRIG_NONE ? "No trigger" : trigName(c.trigger);
    if (!x.on) x.then = x.id + ".file";
    t.push_back(x);
  }
  return t;
}
std::vector<Tile> Rig::soundDetail(int p) {
  std::vector<Tile> t;
  Tile x;
  x.kind = Tile::Pick, x.id = mid('p', p, "file"), x.title = "Sound", x.value = s_.pads[p].file[0] ? s_.pads[p].file : NOTHING;
  t.push_back(x);
  if (!s_.pads[p].file[0]) return t;
  static constexpr const char *REST[][2] = {{"trig", "Starts with"}, {"out", "Plays on"}, {"level", "Level"}, {"semis", "Pitch"},
                                            {"stretch", "Length"}, {"attack", "Attack"}, {"decay", "Decay"}, {"drive", "Distortion"}, {"keep", "Pitch keeps the length"}};
  for (const auto &r : REST) t.push_back(setting(padKey(p, r[0]), r[1]));
  return t;
}
// Which sounds there are. The one in use is always in the list, also when it is not on the card any more
std::vector<Choice> Rig::soundChoices(int p) const {
  const std::string now = s_.pads[p].file;
  std::vector<Choice> r = {{0, NOTHING, "", "", now.empty()}};
  bool found = now.empty();
  for (size_t i = 0; i < sounds_.size(); i++) {
    r.push_back({(int)i + 1, sounds_[i], "", "", sounds_[i] == now});
    found = found || sounds_[i] == now;
  }
  if (!found) r.insert(r.begin() + 1, {-1, now, "Not on the card", "", true});
  return r;
}

// A sound needs a jack to come out of. out = PAD_OUT_NAMES
void Rig::soundJacks(int out) {
  const uint8_t to = padOutMask(out);
  if (to & 1) put("voct.a", (int)VoctFunc::Samples);
  if (to & 2) put("voct.b", (int)VoctFunc::Samples);
  if (!(to & 4) || audioJack(s_) >= 0) return;
  // an empty CV jack, first the ones that go below 0 V: sound goes both ways
  for (int j : {7, 6, 3, 2, 5, 4, 1, 0})
    if (jackText(j) == NOTHING) {
      put(outKey(j, "jackkind"), (int)JackKind::Samples);
      return;
    }
  problem_ = "No CV jack is free. Pull a cable out of one first";
}
void Rig::chooseSound(int p, int v) {
  if (v < 0 || v > (int)sounds_.size()) return;
  setSound(p, v ? sounds_[v - 1] : "");
}
void Rig::setSound(int p, const std::string &file) {
  const std::string key = padKey(p, "file");
  if (file == s_.pads[p].file || !patchio::set(s_, key, file)) return;
  edits_.push_back({key, file});
  if (file.empty()) loose_.insert("sm");
  else soundJacks(s_.pads[p].out);
}
Edits Rig::putSound(int p, const std::string &file) {
  edits_.clear(), problem_.clear();
  if (p >= 0 && p < NUM_PADS) setSound(p, file);
  return edits_;
}

}  // namespace rig
