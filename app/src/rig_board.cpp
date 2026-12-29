// The board of the Build page: blocks with cables between them. rig.h lists the ids of the blocks.
//
// The patch itself has no blocks or cables. It has settings such as "module 1 starts when the key of
// MIDI voice 1 goes down". This file reads those as cables, and turns a new cable into such settings.
#include <algorithm>
#include <cstdlib>

#include "rig.h"
#include "rig_id.h"

using namespace patch;

namespace rig {

static std::string outKey(int m, const char *part) { return "out" + std::to_string(m + 1) + "." + part; }
static std::string modKey(int c, const char *part) { return "mod" + std::to_string(c + 1) + "." + part; }
static std::string padKey(int p, const char *part) { return "pad" + std::to_string(p + 1) + "." + part; }
static int joinOf(const std::string &id) { return id.rfind("join", 0) == 0 && id.size() > 4 && id[4] != 's' ? std::atoi(id.c_str() + 4) - 1 : -1; }

static constexpr int VOICE_TRIG[] = {TRIG_MIDI1, TRIG_MIDI2, TRIG_MIDI3, TRIG_MIDI4};
static constexpr ModSrc VOICE_PITCH[] = {ModSrc::PitchMidi1, ModSrc::PitchMidi2, ModSrc::PitchMidi3, ModSrc::PitchMidi4};
static constexpr VoctFunc VOICE_VOCT[] = {VoctFunc::Voice1, VoctFunc::Voice2, VoctFunc::Voice3, VoctFunc::Voice4};

// Modules that are on or off: into another module they are a trigger, not a voltage that moves something
static bool gateLike(OutMode m) {
  return m == OutMode::Gate || m == OutMode::Clock || m == OutMode::Euclid || m == OutMode::Drums || m == OutMode::Logic;
}
// The first thing a cable moves, and how much. The amount is "the signal as it is" for modules that pass one on
static std::pair<ModParam, double> usual(OutMode m) {
  switch (m) {
    case OutMode::LfoGated: return {ModParam::Rate, 5};
    case OutMode::Envelope: return {ModParam::Decay, 500};
    case OutMode::Fixed: return {ModParam::Fixed, 5};
    case OutMode::Noise: return {ModParam::Depth, 2.5};
    case OutMode::SampleHold: case OutMode::Quantizer: case OutMode::Wobble: return {ModParam::Offset, 5};
    default: return {ModParam::Level, 50};
  }
}

const std::vector<Kind> &Rig::kinds() {
  auto mode = [](OutMode m) { return "m" + std::to_string((int)m); };
  static const std::vector<Kind> K = {
      {"keys", "Keys", "MIDI: the notes you play", "gate", true},
      {"seq", "Sequencer", "Plays the notes you put in", "clk", true},
      {"clock", "Clock", "Pulses in tempo", "clk", true},
      {mode(OutMode::Envelope), "Envelope", "Opens and closes with each note", "env", true},
      {mode(OutMode::LfoGated), "LFO", "A slow wave", "lfo", true},
      {mode(OutMode::SampleHold), "Random", "A new voltage on each trigger", "lfo", true},
      {mode(OutMode::Wobble), "Wobble", "Makes a pitch a little unsteady", "lfo", true},
      {mode(OutMode::Quantizer), "Quantizer", "Moves a voltage to the notes of a scale", "pitch", true},
      {mode(OutMode::Euclid), "Euclid", "Hits spread over steps", "clk"},
      {mode(OutMode::Drums), "Drum pattern", "One drum of a ready rhythm", "clk"},
      {mode(OutMode::Logic), "Logic", "Two gates into one", "gate"},
      {mode(OutMode::Gate), "Gate copy", "High while its trigger is high", "gate"},
      {mode(OutMode::Noise), "Noise", "White, pink, brown, blue", "lfo"},
      {mode(OutMode::Fixed), "Fixed voltage", "Always the same", "fix"},
      {mode(OutMode::Velocity), "Velocity", "How hard you play", "gate"},
      {"samples", "Samples", "The drum sounds of the SD card", "pitch"},
      {"button", "Button", "One of the 8 on the panel", "gate"},
      {"wheel", "Mod wheel", "MIDI: the mod wheel", "gate"},
      {"bend", "Pitch bend", "MIDI: the pitch wheel", "gate"},
      {"cc", "MIDI CC", "MIDI: a knob of your keyboard", "gate"},
      {"any", "Any note", "MIDI: every key that goes down", "gate"},
  };
  return K;
}

std::unordered_map<std::string, std::string> Rig::values() const {
  std::unordered_map<std::string, std::string> v;
  for (const auto &x : index_) v.emplace(x.first, patchio::valueText(x.second));
  return v;
}

std::string Rig::value(const std::string &key) const {
  const auto it = index_.find(key);
  return it == index_.end() ? "" : patchio::valueText(it->second);
}
void Rig::restore(const Edits &old) {
  for (const auto &e : old) patchio::set(s_, e.first, e.second);
}

// ---------------------------------------------------------------- settings -> cables
std::string Rig::voctNode(int o) const {
  const VoctFunc f = s_.voct[o];
  if (voctVoice(f) >= 0) return mid('k', voctVoice(f));
  if (voctSeq(f, o)) return mid('q', voctSeq(f, o) - 1);
  int m = voctModule(f);
  for (int n = 0; m >= 0 && n < modules_; n++) {  // a Wobble or Quantizer: who plays the pitch that goes in?
    if (s_.module(m).mode == OutMode::MidiPitch) return trigNode(s_.module(m).trigger);
    int before = -1;
    for (int k = 0; k < routes_; k++) {
      const ModRoute &c = s_.route(k);
      if (c.dst != m || c.param != ModParam::Offset || c.src == ModSrc::Off) continue;
      const std::string from = srcNode((int)c.src);
      if (from[0] != 'm') return from;
      before = numOf(from) - 1;
    }
    m = before;
  }
  return "";
}
std::string Rig::trigNode(int t) const {
  if (t == TRIG_NONE || t < 0 || t >= TRIG_COUNT) return "";
  if (t < 8) return mid('g', t);
  for (int v = 0; v < 4; v++)
    if (t == VOICE_TRIG[v]) return mid('k', v);
  if (t == TRIG_SEQ || t == TRIG_SEQ2) return mid('q', t - TRIG_SEQ);
  if (t == TRIG_VOCTA || t == TRIG_VOCTB) {
    const std::string who = voctNode(t - TRIG_VOCTA);
    if (!who.empty()) return who;
  }
  if (const int m = moduleOfTrig((uint8_t)t); m >= 0) return s_.module(m).mode == OutMode::Off ? "" : mid('m', m);
  if (t >= TRIG_BTN1 && t < TRIG_BTN1 + NUM_OUT) return mid('b', t - TRIG_BTN1);
  return "t" + std::to_string(t);
}
std::string Rig::srcNode(int v) const {
  auto in = [&](ModSrc first, int n) { return v >= (int)first && v < (int)first + n ? v - (int)first : -1; };
  if (v <= 0 || v >= (int)ModSrc::COUNT) return "";
  int n = moduleOfSrc((ModSrc)v);
  if (n < 0) n = in(ModSrc::Cv1, NUM_OUT);
  if (n >= 0) return s_.module(n).mode == OutMode::Off ? "" : mid('m', n);
  if ((n = in(ModSrc::Btn1, 8)) >= 0) return mid('b', n);
  if ((n = in(ModSrc::Gate1, 8)) >= 0) return mid('g', n);
  if ((n = in(ModSrc::AudioL, 2)) >= 0) return "t" + std::to_string(TRIG_AUDIO_L + n);
  if ((n = in(ModSrc::PitchSeq1, 2)) >= 0) return mid('q', n);
  for (int k = 0; k < 4; k++)
    if (v == (int)VOICE_PITCH[k]) return mid('k', k);
  if ((n = in(ModSrc::Vel1, 2)) >= 0) return mid('k', n);
  if ((n = in(ModSrc::Vel3, 2)) >= 0) return mid('k', n + 2);
  return "s" + std::to_string(v);
}

std::vector<Cable> Rig::cables() {
  std::vector<Cable> r;
  auto add = [&](const std::string &id, const std::string &from, const std::string &to, const char *tint) {
    if (!from.empty() && from != to) r.push_back({id, from, to, tint});
  };
  for (int o = 0; o < 2; o++) {
    const VoctFunc f = s_.voct[o];
    const int m = voctModule(f);
    if (f == VoctFunc::Samples) add(mid('v', o), "sm", mid('v', o), "pitch");
    else if (m >= 0) add(mid('v', o), s_.module(m).mode == OutMode::Off ? "" : mid('m', m), mid('v', o), "pitch");
    else if (f != VoctFunc::Drift) add(mid('v', o), voctNode(o), mid('v', o), "pitch");
  }
  for (int j = 0; j < NUM_OUT; j++) {
    const int m = moduleOf(j), x = s_.extra[j].jackSrc;
    std::string from;
    const char *tint = "clk";
    if (m >= 0) from = s_.module(m).mode == OutMode::Off ? "" : mid('m', m), tint = "mod";
    switch ((JackKind)s_.extra[j].jackKind) {
      case JackKind::Gate: from = trigNode(x); break;
      case JackKind::Value: from = srcNode(x), tint = "mod"; break;
      case JackKind::VoctCopy: from = voctNode(x & 1), tint = "pitch"; break;
      case JackKind::Samples: from = "sm", tint = "pitch"; break;
      default: break;
    }
    add(mid('j', j), from, mid('j', j), tint);
  }
  for (int c = 0; c < routes_; c++) {
    const ModRoute &x = s_.route(c);
    if (x.src == ModSrc::Off || x.dst >= NUM_MODULES || s_.module(x.dst).mode == OutMode::Off) continue;
    add(mid('c', c), srcNode((int)x.src), mid('m', x.dst), isPitch(x.src) ? "pitch" : "mod");
  }
  for (int m = 0; m < modules_; m++) {
    const OutMode mode = s_.module(m).mode;
    const bool compare = mode == OutMode::Logic && s_.rhythmOf(m).op == (uint8_t)rhythm::Op::Compare;
    if (usesTrigger(mode) && !compare) add(outKey(m, "gate"), trigNode(s_.module(m).trigger), mid('m', m), "clk");
    if (mode == OutMode::Logic && s_.rhythmOf(m).op <= (uint8_t)rhythm::Op::Nor) add(outKey(m, "inb"), trigNode(s_.rhythmOf(m).inB), mid('m', m), "clk");
    if ((mode == OutMode::Envelope || mode == OutMode::LfoGated) && s_.ports(m).retrig)
      add(outKey(m, "retrig"), trigNode(s_.ports(m).retrig - 1), mid('m', m), "clk");
  }
  for (int q = 0; q < 2; q++) {
    const std::string pre = q ? "seq2." : "seq.", to = mid('q', q);
    add(pre + "run", trigNode(s_.seqPort[q].run), to, "clk");
    add(pre + "dir_in", trigNode(s_.seqPort[q].dir), to, "clk");
    add(pre + "reset", trigNode(s_.seqPort[q].reset), to, "clk");
    add(pre + "next", trigNode(s_.seqBank[q].next), to, "clk");
    add(pre + "prev", trigNode(s_.seqBank[q].prev), to, "clk");
  }
  for (int p = 0; p < NUM_PADS; p++) {
    if (!s_.pads[p].file[0]) continue;
    add(padKey(p, "trig"), trigNode(s_.pads[p].trigger), "sm", "clk");
    for (int n = 0; n < PAD_INS; n++)
      add(padKey(p, PAD_IN_KEYS[n]) + "_in", srcNode(s_.padFx[p].src[n]), "sm", "mod");
  }
  for (int k = 0; k < NUM_JOINS; k++) {  // the second, third... cable into the same input
    const int in = s_.join[k].to - 1;
    std::string to;
    if (in < 0 || (in >= joins::IN_DRUM && in < joins::IN_MORE) || !joins::takes(s_, in, s_.join[k].src)) continue;
    if (joins::moduleOf(in) >= 0) to = mid('m', joins::moduleOf(in));
    else if (in >= joins::IN_SEQ) to = mid('q', (in - joins::IN_SEQ) / 5);
    else if (s_.pads[in - joins::IN_PAD].file[0]) to = "sm";
    if (!to.empty()) add("join" + std::to_string(k + 1) + ".src", trigNode(s_.join[k].src), to, "clk");
  }
  return r;
}

// ---------------------------------------------------------------- the blocks
static bool onPanel(const std::string &id) {
  return id[0] == 'g' || id[0] == 'j' || id[0] == 'v' || id == "t32" || id == "t33";
}
std::string Rig::nodeTitle(const std::string &id) {
  const Id d = parse(id);
  if (d.kind == 'm') {
    for (const Kind &k : kinds())
      if (k.what == "m" + std::to_string((int)s_.module(d.n).mode)) return k.name;
    return OUT_MODE_NAMES[(int)s_.module(d.n).mode];
  }
  if (d.kind) return title(id);
  if (id == "sm") return "Samples";
  const int n = numOf(id);
  if (id[0] == 'k') return n == 1 ? "Keys" : "Keys " + std::to_string(n);
  if (id[0] == 'q') return n == 1 ? "Sequencer" : "Sequencer 2";
  if (id[0] == 't') {
    if (n >= TRIG_CLKOUT1) return "Clock";
    if (n == TRIG_MIDI_ANY) return "Any note";
    if (n == TRIG_AUDIO_L || n == TRIG_AUDIO_R) return n == TRIG_AUDIO_L ? "Audio in L" : "Audio in R";
    return trigName(n);
  }
  return n >= (int)ModSrc::CcOut1 ? "MIDI CC" : sourceName(n);
}

std::vector<Node> Rig::nodes() {
  std::vector<Node> r;
  const std::vector<Cable> all = cables();
  auto add = [&](const std::string &id) {
    if (id.empty() || onPanel(id)) return;
    for (const Node &n : r)
      if (n.id == id) return;
    Node n;
    n.id = id;
    n.title = nodeTitle(id);
    n.out = true;
    n.in = id[0] == 'm' || id[0] == 'q' || id == "sm";
    n.tint = id[0] == 'm' ? tintOf(id) : id == "sm" ? "pitch" : id[0] == 'q' || id[0] == 't' ? "clk" : "gate";
    const int k = numOf(id);
    if (id[0] == 'm') {
      if (!curve(id).y.empty()) n.curve = id;
      else if (s_.module(k - 1).mode == OutMode::Clock) n.sub = DIV_NAMES[s_.module(k - 1).div];
    } else if (id[0] == 'k') n.sub = s_.midi.voices == 2 ? (k == 1 ? "Lowest" : "Highest") : "MIDI";
    else if (id[0] == 'q') n.sub = "Bank " + std::to_string(s_.seqBank[k - 1].bank + 1);
    else if (id[0] == 't' && k >= TRIG_CLKOUT1) n.sub = DIV_NAMES[s_.io.clk[k - TRIG_CLKOUT1]];
    else if (id[0] == 's' && k >= (int)ModSrc::CcOut1) n.sub = "CC " + std::to_string(s_.io.cc[k - (int)ModSrc::CcOut1]);
    r.push_back(n);
  };
  for (const std::string &id : loose_) add(id);
  for (const Cable &c : all) add(c.from), add(c.to);
  for (int m = 0; m < modules_; m++)
    if (s_.module(m).mode != OutMode::Off) add(mid('m', m));
  if (s_.seq2.on) add("q2");
  for (const SampleCfg &p : s_.pads)
    if (p.file[0]) add("sm");
  // the row: one below the block that feeds it. A loop of cables ends after 3 rounds
  auto at = [&](const std::string &id) { return std::find_if(r.begin(), r.end(), [&](const Node &n) { return n.id == id; }); };
  for (Node &n : r) n.depth = n.id[0] == 'm' || n.id == "sm" ? 1 : 0;
  for (int round = 0; round < 3; round++)
    for (const Cable &c : all) {
      const auto a = at(c.from), b = at(c.to);
      if (a != r.end() && b != r.end() && b->id[0] != 'q') b->depth = std::max(b->depth, std::min(3, a->depth + 1));
    }
  for (const Cable &c : all)
    if (c.to[0] == 'j' && at(c.from) != r.end() && at(c.from)->jack < 0) at(c.from)->jack = numOf(c.to) - 1;
  std::sort(r.begin(), r.end(), [](const Node &a, const Node &b) { return a.depth != b.depth ? a.depth < b.depth : a.id < b.id; });
  return r;
}

std::string Rig::about(const std::string &id) {
  if (id.empty()) return "";
  if (id[0] == 'm')
    for (const Kind &k : kinds())
      if (k.name == nodeTitle(id)) return k.about;
  switch (id[0]) {
    case 'k': return "To V/oct it is the note, to other places it is on while the key is down";
    case 'q': return "To V/oct it is the note, to other places a pulse per step. A gate into it starts it";
    case 'b': return "On while you hold the button";
    case 'g': return "A gate from your other modules";
    case 'v': return "The pitch for an oscillator";
    case 'j': return "A control voltage for your other modules";
    default: break;
  }
  if (id == "sm") return "Each trigger that goes in plays the next sound. Tap Sounds to choose them";
  if (id == "t32" || id == "t33") return "On while the sound on this input is loud enough";
  for (const Kind &k : kinds())
    if (k.name == nodeTitle(id)) return k.about;
  return "";
}

// The few settings that matter most. All the others are in detail()
std::vector<Tile> Rig::basics(const std::string &id) {
  std::vector<Tile> t;
  auto set = [&](const std::string &key, const char *title) { t.push_back(setting(key, title)); };
  const int n = numOf(id);
  if (id[0] == 'm') {
    const int m = n - 1;
    auto own = [&](const char *part, const char *title) { set(outKey(m, part), title); };
    switch (s_.module(m).mode) {
      case OutMode::Envelope: own("attack_ms", "Attack"), own("decay_ms", "Decay"), own("sustain", "Sustain"), own("release_ms", "Release"); break;
      case OutMode::LfoGated: own("shape", "Shape"), own(s_.module(m).sync ? "div" : "rate", "Speed"), own("depth", "Depth"); break;
      case OutMode::SampleHold: own("depth", "Random"); break;
      case OutMode::Wobble: own("depth", "Depth"), own("rate", "Speed"); break;
      case OutMode::Quantizer: own("qscale", "Scale"); if (s_.extraOf(m).qscale) own("qkey", "Key"); break;
      case OutMode::Clock: own("div", "How often"); break;
      case OutMode::Euclid: own("hits", "Hits"), own("steps", "Steps"), own("div", "Step length"); break;
      case OutMode::Drums: own("voice", "Drum"), own("fill", "Busy"), own("map", "Style"); break;
      case OutMode::Logic: own("op", "Rule"); break;
      case OutMode::Noise: own("noise", "Colour"), own("depth", "Depth"); break;
      case OutMode::Fixed: own("fixed", "Voltage"); break;
      default: if (!givesNotes(s_.module(m).mode)) own("level", "Level");
    }
  } else if (id[0] == 'k') {
    set("midi.voices", "Keys at once"), set("midi.glide", "Glide"), set("midi.channel", "MIDI channel");
  } else if (id[0] == 'q') {
    set("clock.bpm", "Tempo"), set(n == 2 ? "seq2.div" : "seq.div", "Step length"), set(n == 2 ? "seq2.gate" : "seq.gate", "Note length");
  } else if (id[0] == 't' && n >= TRIG_CLKOUT1) {
    set("clock.bpm", "Tempo"), set("clock.out" + std::to_string(n - TRIG_CLKOUT1 + 1), "How often");
  } else if (id[0] == 's' && id != "sm" && n >= (int)ModSrc::CcOut1) {
    set("midi.cc" + std::to_string(n - (int)ModSrc::CcOut1 + 1), "CC number");
  } else if (id[0] == 'b' || id[0] == 'g') {
    set((id[0] == 'b' ? "btn" : "gate") + std::to_string(n) + ".func", "Also does");
  } else if (id[0] == 'c' && s_.route(n - 1).src != ModSrc::Off) {
    t = detail(id);
    t.erase(std::remove_if(t.begin(), t.end(), [&](const Tile &x) { return x.kind == Tile::Open || x.id == id + ".src"; }), t.end());
  }
  return t;
}

// ---------------------------------------------------------------- changes
Edits Rig::add(const std::string &what) {
  edits_.clear(), problem_.clear(), new_.clear();
  const std::vector<Node> have = nodes();
  auto shown = [&](const std::string &id) {
    return std::any_of(have.begin(), have.end(), [&](const Node &n) { return n.id == id; });
  };
  auto first = [&](char kind, int from, int count) {  // the first one that isn't on the board yet
    for (int i = from; i < from + count; i++)
      if (!shown(std::string(1, kind) + std::to_string(i))) return std::string(1, kind) + std::to_string(i);
    problem_ = "They are all on the board already";
    return std::string();
  };
  if (what[0] == 'm' && what.size() > 1 && what[1] >= '0' && what[1] <= '9') {
    const OutMode mode = (OutMode)numOf(what);
    // CV 3, 4, 7 and 8 go below 0 V too. A module works in the range of the jack with its number
    // The order in which places are taken; on an older module only the first 8 are there
    static constexpr int SWINGS[] = {7, 6, 3, 2, 15, 14, 11, 10, 5, 4, 1, 0, 13, 12, 9, 8}, UP[] = {0, 1, 4, 5, 8, 9, 12, 13, 7, 6, 3, 2, 15, 14, 11, 10};
    int m = -1;
    for (int k = 0; k < NUM_MODULES && m < 0; k++) {
      const int i = swings(mode) || followsInput(mode) ? SWINGS[k] : UP[k];
      if (i < modules_ && s_.module(i).mode == OutMode::Off && !usedInside(i)) m = i;
    }
    if (m < 0) return problem_ = "All " + std::to_string(modules_) + " modules are in use. Remove one first", edits_;
    for (int j : jacksOf(m)) drop(mid('j', j));
    setMode(m, mode);
    if (usesTrigger(mode)) put(outKey(m, "gate"), TRIG_NONE);
    if (mode == OutMode::Logic) put(outKey(m, "inb"), TRIG_NONE);
    put(outKey(m, "retrig"), 0);
    if (mode == OutMode::Euclid || mode == OutMode::Drums) put(outKey(m, "div"), DIV_16TH);
    new_ = mid('m', m);
    return edits_;
  }
  if (what == "keys") new_ = first('k', 1, 4);
  else if (what == "seq") new_ = first('q', 1, 2);
  else if (what == "clock") new_ = first('t', TRIG_CLKOUT1, NUM_CLK_OUT);
  else if (what == "button") new_ = first('b', 1, 8);
  else if (what == "cc") new_ = first('s', (int)ModSrc::CcOut5, 8);
  else if (what == "wheel") new_ = first('s', (int)ModSrc::ModWheel, 1);
  else if (what == "bend") new_ = first('s', (int)ModSrc::Bend, 1);
  else if (what == "any") new_ = first('t', TRIG_MIDI_ANY, 1);
  else if (what == "samples") new_ = shown("sm") ? "" : "sm", problem_ = new_.empty() ? "They are on the board already" : "";
  if (new_.empty()) return edits_;
  loose_.insert(new_);
  if (new_ == "q2") put("seq2.on", 1);
  if (new_[0] == 'k') {
    const int v = new_[1] - '0';
    if (v > s_.midi.voices) put("midi.voices", v == 2 ? 2 : 4);
  }
  return edits_;
}

// Pull out one cable
void Rig::drop(const std::string &id) {
  const Id d = parse(id);
  const int join = joinOf(id);
  if (join >= 0) {
    s_.join[join] = JoinCfg{};
    return putText("joins");
  }
  if (d.kind == 'v') put(d.n ? "voct.b" : "voct.a", (int)VoctFunc::Drift);
  else if (d.kind == 'j') put(outKey(d.n, "jackkind"), 0), put(outKey(d.n, "jackout"), 0), put(outKey(d.n, "jack"), JACK_NOTHING);
  else if (d.kind == 'c') {
    const int m = s_.route(d.n).dst;
    put(modKey(d.n, "src"), 0);
    // S&H without a signal makes random voltages again. With one its own range was 0: that would be silence
    if (m < NUM_MODULES && s_.module(m).mode == OutMode::SampleHold && s_.module(m).depth == 0) put(outKey(m, "depth"), 2.5);
  } else if (id.size() > 7 && (id.substr(id.size() - 7) == ".retrig" || id.substr(id.size() - 3) == "_in") && id.substr(id.size() - 6) != "dir_in") put(id, 0);
  else if (index_.count(id)) put(id, TRIG_NONE);
}
std::string Rig::inputOf(const std::string &id) const {
  const int join = joinOf(id);
  return join < 0 ? id : s_.join[join].to ? joins::keyOf(s_.join[join].to - 1) : "";
}
bool Rig::addTrig(const std::string &key, int t) {
  const int in = joins::inOf(key);
  const int now = in < 0 ? (int)TRIG_NONE : joins::first(s_, in);
  if (!manyCables_ || trigNode(now).empty() || !joins::takes(s_, in, t)) return putTrig(key, t), true;
  bool there = now == t;
  int slot = -1;
  for (int k = NUM_JOINS - 1; k >= 0; k--) {
    if (!s_.join[k].to) slot = k;
    else there = there || (s_.join[k].to == in + 1 && s_.join[k].src == t);
  }
  if (there) return problem_ = "There is a cable that does that already", false;
  if (slot < 0) return problem_ = "12 extra cables is the most. Remove one first", false;
  s_.join[slot].to = in + 1, s_.join[slot].src = t;
  putText("joins");
  return true;
}
// An input that lost its first cable gets the next one, and cables of a block that is gone go too
void Rig::settle() {
  uint8_t was[joins::IN_COUNT];
  for (int i = 0; i < joins::IN_COUNT; i++) was[i] = joins::setting(s_, i);
  if (joins::tidy(s_)) {
    for (int i = 0; i < joins::IN_COUNT; i++)
      if (was[i] != joins::setting(s_, i)) putText(joins::keyOf(i));
    putText("joins");
  }
  // it goes to the module last: by then its inputs are right
  std::stable_partition(edits_.begin(), edits_.end(), [](const auto &e) { return e.first != "joins"; });
}
Edits Rig::cut(const std::string &id) {
  edits_.clear(), problem_.clear();
  for (const Cable &c : cables())
    if (c.id == id) {
      loose_.insert(c.from);  // both blocks stay on the board
      if (c.to == "sm" || c.to[0] == 'q') loose_.insert(c.to);
      drop(id);
      break;
    }
  settle();
  return edits_;
}
Edits Rig::remove(const std::string &id) {
  edits_.clear(), problem_.clear();
  if (onPanel(id)) return edits_;
  for (const Cable &c : cables()) {
    if (c.from != id && c.to != id) continue;
    // the block at the other end stays
    const std::string &other = c.from == id ? c.to : c.from;
    if (!onPanel(other) && other[0] != 'm') loose_.insert(other);
    drop(c.id);
  }
  loose_.erase(id);
  if (id[0] == 'm') setMode(numOf(id) - 1, OutMode::Off);
  if (id == "q2") put("seq2.on", 0);
  if (id == "sm")
    for (int p = 0; p < NUM_PADS; p++) {
      const std::string key = padKey(p, "file");
      if (s_.pads[p].file[0] && patchio::set(s_, key, "")) edits_.push_back({key, ""});
    }
  settle();
  return edits_;
}

// All the sounds play on every jack that has a cable from Samples
void Rig::soundsOut() {
  const int mask = (s_.voct[0] == VoctFunc::Samples ? 1 : 0) | (s_.voct[1] == VoctFunc::Samples ? 2 : 0) | (audioJack(s_) >= 0 ? 4 : 0);
  for (int o = 0; o < 8; o++)
    if (padOutMask(o) == mask)
      for (int p = 0; p < NUM_PADS; p++)
        if (!s_.padFx[p].solo) put(padKey(p, "out"), o);
}

bool Rig::addCable(const std::string &from, int src, int m, ModParam p, double amount) {
  int slot = -1;
  for (int c = 0; c < routes_; c++) {
    const ModRoute &x = s_.route(c);
    if (x.src == ModSrc::Off) {
      if (slot < 0) slot = c;
      continue;
    }
    if (x.dst != m || x.param != p) continue;
    if (srcNode((int)x.src) == from) return problem_ = "There is a cable between those already", false;
    if (followsInput(s_.module(m).mode) && p == ModParam::Offset) {  // only one signal goes through
      slot = c;
      break;
    }
  }
  if (slot < 0) return problem_ = "All " + std::to_string(routes_) + " cables between modules are in use. Remove one first", false;
  if (s_.module(m).mode == OutMode::SampleHold && p == ModParam::Offset) put(outKey(m, "depth"), 0);  // hold the signal itself
  put(modKey(slot, "to"), m), put(modKey(slot, "param"), (int)p), put(modKey(slot, "amount"), amount), put(modKey(slot, "src"), src);
  return true;
}

// What comes out of a block: a trigger, a value, or both
Rig::Signal Rig::signal(const std::string &from) const {
  static constexpr ModSrc VELOCITY[] = {ModSrc::Vel1, ModSrc::Vel2, ModSrc::Vel3, ModSrc::Vel4};
  Signal r;
  const Id a = parse(from);
  const int n = from == "sm" ? 0 : numOf(from);
  if (a.kind == 'g') r.trig = a.n, r.src = (int)ModSrc::Gate1 + a.n;
  else if (a.kind == 'b') r.trig = TRIG_BTN1 + a.n, r.src = (int)ModSrc::Btn1 + a.n;
  else if (a.kind == 'm') {
    r.src = (int)modSrcOf(a.n);
    if (gateLike(s_.module(a.n).mode)) r.trig = trigHigh(a.n);
  } else if (from[0] == 'k') r.trig = VOICE_TRIG[n - 1], r.src = (int)VOICE_PITCH[n - 1], r.vel = (int)VELOCITY[n - 1];
  else if (from[0] == 'q') r.trig = TRIG_SEQ + n - 1, r.src = (int)ModSrc::PitchSeq1 + n - 1;
  else if (from[0] == 't') r.trig = n, r.src = n == TRIG_AUDIO_L || n == TRIG_AUDIO_R ? (int)ModSrc::AudioL + n - TRIG_AUDIO_L : 0;
  else if (from != "sm") r.src = n;
  return r;
}

// A new cable. You only say from where to where; what it does there follows from the two blocks
Edits Rig::connect(const std::string &from, const std::string &to) {
  edits_.clear(), problem_.clear();
  auto no = [&](const char *why) { return problem_ = why, Edits(); };
  if (from.empty() || to.empty() || from == to) return no("A cable goes from one block to another");
  const Id a = parse(from), b = parse(to);
  if (a.kind == 'j' || a.kind == 'v') return no("That is an output of the panel: end the cable there");
  if (b.kind == 'g' || to == "t32" || to == "t33") return no("That is an input of the panel: start the cable there");

  const int n = from == "sm" ? 0 : numOf(from);
  const bool keys = from[0] == 'k', seq = from[0] == 'q';
  if (a.kind == 'm' && s_.module(a.n).mode == OutMode::Off) return no("There is no module");
  const Signal has = signal(from);
  const int trig = has.trig, src = has.src;

  if (b.kind == 'v') {
    int f = -1;
    if (keys) f = (int)VOICE_VOCT[n - 1];
    else if (seq) f = (int)VoctFunc::Seq1 + n - 1;
    else if (a.kind == 'm') f = (int)VoctFunc::Mod1 + a.n;
    else if (from == "sm") f = (int)VoctFunc::Samples;
    if (f < 0) return no("V/oct needs notes: Keys, a Sequencer, or a module with a pitch");
    put(b.n ? "voct.b" : "voct.a", f);
    if (from == "sm") soundsOut();
  } else if (b.kind == 'j') {
    if (from == "sm") {  // one CV jack at a time: the cable moves
      const int was = audioJack(s_);
      if (was >= 0 && was != b.n) drop(mid('j', was));
      put(outKey(b.n, "jackkind"), (int)JackKind::Samples);
      soundsOut();
      return edits_;
    }
    const bool gate = a.kind != 'm' && trig != TRIG_NONE;
    put(outKey(b.n, "jackout"), 0);
    if (a.kind == 'm') put(outKey(b.n, "jackkind"), 0), put(outKey(b.n, "jack"), jackValue(a.n));
    else put(outKey(b.n, "jackkind"), (int)(gate ? JackKind::Gate : JackKind::Value)), put(outKey(b.n, "jacksrc"), gate ? trig : src);
  } else if (b.kind == 'm') {
    const OutMode mode = s_.module(b.n).mode;
    if (from == "sm") return no("Samples go to a V/oct or CV jack");
    if (mode == OutMode::Off) return no("There is no module");
    if ((keys || seq) && followsInput(mode)) {  // their notes go through it
      addCable(from, src, b.n, ModParam::Offset, 5);
    } else if (mode == OutMode::Logic && trig != TRIG_NONE) {
      // A first, then B
      const bool two = s_.rhythmOf(b.n).op <= (uint8_t)rhythm::Op::Nor;
      addTrig(outKey(b.n, two && s_.module(b.n).trigger != TRIG_NONE && (!manyCables_ || s_.rhythmOf(b.n).inB == TRIG_NONE) ? "inb" : "gate"), trig);
    } else if (trig != TRIG_NONE && usesTrigger(mode) && mode != OutMode::MidiPitch) {
      addTrig(outKey(b.n, "gate"), trig);
    } else if (mode == OutMode::MidiPitch && keys) {
      put(outKey(b.n, "gate"), trig);
    } else if (src) {
      const auto u = usual(mode);
      addCable(from, src, b.n, u.first, u.second);
    } else {
      return no("This module doesn't listen to a trigger");
    }
  } else if (to[0] == 'q') {
    if (trig == TRIG_NONE) return no("A sequencer needs a trigger: a gate, a button or a key");
    const int q = to[1] - '1';
    const std::string pre = q ? "seq2." : "seq.";
    // it plays while the first cable is high, the second one puts it back at step 1, more of them make it play too
    if (s_.seqPort[q].run == TRIG_NONE) put(pre + "run", trig);
    else addTrig(pre + (manyCables_ && s_.seqPort[q].reset != TRIG_NONE ? "run" : "reset"), trig);
  } else if (to == "sm") {
    if (trig == TRIG_NONE) return no("Samples need a trigger: a gate, a clock or a key");
    int pad = -1;
    for (int p = NUM_PADS - 1; p >= 0; p--)
      if (s_.pads[p].file[0] && s_.pads[p].trigger == TRIG_NONE) pad = p;
    for (int p = NUM_PADS - 1; p >= 0 && pad < 0 && manyCables_; p--)  // all of them have one: next to that of the first sound
      if (s_.pads[p].file[0] && (p == 0 || std::none_of(s_.pads, s_.pads + p, [](const SampleCfg &x) { return x.file[0] != 0; }))) pad = p;
    if (pad < 0) return no("Every sound has a trigger already. Remove one of those cables first");
    addTrig(padKey(pad, "trig"), trig);
  } else {
    return no("Nothing can go into that block");
  }
  return edits_;
}

}  // namespace rig
