// The Sequencer page and the rules that switch patches and banks.
#include <algorithm>
#include <cstdlib>
#include <memory>

#include "rig.h"
#include "rig_id.h"

using namespace patch;

namespace rig {

// ---------------------------------------------------------------- a bank of a sequencer
// The firmware keeps a bank in three settings: "seq.notes" or "seq.b2" (steps 1-16), "seq.x2" (steps
// 17-64) and "seq.v2" (how hard, per step).
static std::string seqKey(int q, const std::string &name) { return (q ? "seq2." : "seq.") + name; }
static std::string bankKey(int q, int b, const char *part) { return seqKey(q, part + std::to_string(b + 1)); }

std::string Rig::stepsKey(int q, int b) { return b ? bankKey(q, b, "b") + "steps" : seqKey(q, "steps"); }

std::vector<Step> Rig::steps(int q, int b) {
  std::vector<Step> r;
  for (int i = 0; i < bankSteps(s_, q, b); i++) {
    Step x;
    x.note = stepNote(s_, q, b, i);
    x.vel = stepVel(s_.seqMore[q].vel[b], i);
    // the same rule as in sequencer.h: only the same note can go on
    x.tied = x.vel == SEQ_TIE && i && x.note && stepNote(s_, q, b, i - 1) == x.note;
    if (x.vel == SEQ_TIE) x.vel = 0;
    r.push_back(x);
  }
  return r;
}

bool Rig::heard(int q) const {
  const ModSrc pitch = q ? ModSrc::PitchSeq2 : ModSrc::PitchSeq1;
  if (s_.seqMore[q].toMidi) return true;
  for (int o = 0; o < 2; o++)
    if (voctSeq(s_.voct[o], o) == q + 1) return true;
  for (int m = 0; m < modules_; m++)
    if (const OutCfg &o = s_.module(m); (o.mode == OutMode::SeqPitch && !q) || (o.mode != OutMode::Off && usesTrigger(o.mode) && o.trigger == (q ? TRIG_SEQ2 : TRIG_SEQ))) return true;
  for (int c = 0; c < routes_; c++)
    if (s_.route(c).src == pitch) return true;
  return false;
}

void Rig::putText(const std::string &key) {
  const std::string text = patchio::valueText(index_.at(key));
  for (auto &e : edits_)
    if (e.first == key) {
      e.second = text;
      return;
    }
  edits_.push_back({key, text});
}
void Rig::putBank(int q, int b) {
  putText(b ? bankKey(q, b, "b") : seqKey(q, "notes"));
  putText(bankKey(q, b, "x"));
  putText(bankKey(q, b, "v"));
}

Edits Rig::setStep(int q, int b, int i, int note, int vel) {
  edits_.clear();
  if (i < 0 || i >= SEQ_LONG || note < 0 || note > 127 || vel < 0 || vel > SEQ_TIE) return {};
  stepNote(s_, q, b, i) = (uint8_t)note;
  setStepVel(s_.seqMore[q].vel[b], i, (uint8_t)vel);
  putText(i >= SEQ_MAX ? bankKey(q, b, "x") : b ? bankKey(q, b, "b") : seqKey(q, "notes"));
  putText(bankKey(q, b, "v"));
  if (!q && s_.seq.source) put("seq.source", 0);  // it played a MIDI file: the steps from now on
  if (q && !s_.seq2.on) put("seq2.on", 1);
  return edits_;
}

void Rig::copyBank(int q, int b) { clip_ = steps(q, b); }
Edits Rig::pasteBank(int q, int b) {
  edits_.clear();
  if (clip_.empty()) return {};
  for (int i = 0; i < SEQ_LONG; i++) {
    const Step x = i < (int)clip_.size() ? clip_[i] : Step();
    stepNote(s_, q, b, i) = (uint8_t)x.note;
    setStepVel(s_.seqMore[q].vel[b], i, x.tied ? SEQ_TIE : (uint8_t)x.vel);
  }
  putBank(q, b);
  put(stepsKey(q, b), (double)clip_.size());
  return edits_;
}
Edits Rig::clearBank(int q, int b) {
  edits_.clear();
  for (int i = 0; i < SEQ_LONG; i++) {
    stepNote(s_, q, b, i) = 0;
    setStepVel(s_.seqMore[q].vel[b], i, 0);
  }
  putBank(q, b);
  return edits_;
}

std::vector<Tile> Rig::seqTiles(int q) {
  std::vector<Tile> t;
  auto add = [&](const char *name, const char *title) { t.push_back(setting(seqKey(q, name), title)); };
  add("div", "Step length");
  add("gate", "Gate length (%)");
  add("direction", "Direction");
  add("transpose", "Transpose");
  if (q) add("on", "Second sequencer");
  else add("keytranspose", "Follow the keys"), add("source", "Plays");
  add("run", "Runs while");
  add("reset", "Back to step 1 on");
  add("bank", "Starts with");
  // the older way to change banks, only when this patch uses it: the rules can do more
  if (s_.seqBank[q].next != TRIG_NONE) add("next", "To the next bank");
  if (s_.seqBank[q].prev != TRIG_NONE) add("prev", "To the previous bank");
  return t;
}

// ---------------------------------------------------------------- the drums
// "drum.4" is drum 4 in pattern 1, "pat3.4" the same drum in pattern 3
static std::string hitsKey(int p, int drum) { return (p ? "pat" + std::to_string(p + 1) : "drum") + "." + std::to_string(drum + 1); }
std::string Rig::drumStepsKey(int p) { return p ? "pat" + std::to_string(p + 1) + ".steps" : "drum.steps"; }

// Each step is one bit
bool Rig::drumHit(int p, int drum, int i) {
  return drum >= 0 && drum < NUM_PADS && i >= 0 && i < DRUM_STEPS && (patHits(s_, p)[drum][i / 8] >> (i % 8) & 1);
}
Edits Rig::flipHit(int p, int drum, int i) {
  edits_.clear(), problem_.clear();
  if (p < 0 || p >= DRUM_PATTERNS || drum < 0 || drum >= NUM_PADS || i < 0 || i >= DRUM_STEPS) return {};
  patHits(s_, p)[drum][i / 8] ^= 1 << (i % 8);
  putText(hitsKey(p, drum));
  if (!s_.drum.on) put("drum.on", 1);
  return edits_;
}
Edits Rig::clearDrums(int p) {
  edits_.clear();
  if (p < 0 || p >= DRUM_PATTERNS) return {};
  for (int d = 0; d < NUM_PADS; d++) {
    for (uint8_t &b : patHits(s_, p)[d]) b = 0;
    putText(hitsKey(p, d));
  }
  return edits_;
}
void Rig::drumTo(int drum, int jack) {
  const int was = drumJack(s_, drum);
  auto key = [](int j, const char *part) { return "out" + std::to_string(j + 1) + "." + part; };
  if (was == jack) return;
  if (was >= 0) put(key(was, "jackkind"), 0), put(key(was, "jack"), JACK_NOTHING);
  if (jack < 0 || jack >= NUM_OUT) return;
  put(key(jack, "jackkind"), (int)JackKind::Gate), put(key(jack, "jacksrc"), TRIG_DSEQ1 + drum);
  if (!s_.drum.on) put("drum.on", 1);
}
Edits Rig::drumsOut() {
  edits_.clear();
  for (int d = 0; d < NUM_PADS; d++) drumTo(d, d);
  return edits_;
}

// ---------------------------------------------------------------- rules
using switcher::Rule;
using switcher::Source;
using switcher::Target;
using switcher::When;

static int targetChoice(Target t) { return (int)t; }
static const char *targetName(Target t) {
  return t == Target::Seq1 ? "Sequencer 1" : t == Target::Seq2 ? "Sequencer 2" : t == Target::AllBanks ? "Everything" : "Patch";
}
static const char *whenName(const Rule &r, When w) {
  const bool level = r.source == Source::CvOut || r.source == Source::Control;
  switch (w) {
    case When::GoesOn: return level ? "Goes above" : "Goes on";
    case When::GoesOff: return level ? "Goes below" : "Goes off";
    case When::Twice: return "Twice quickly";
    case When::Held: return level ? "Stays above" : "Is held";
    default: return "Every few times";
  }
}

bool Rig::loadRule(int i, const std::string &text) { return i >= 0 && i < switcher::RULES && switcher::fromText(text, rules_[i]); }

// One part as text: what the tile of it says
std::string Rig::rulePart(int n, const std::string &part) const {
  const Rule &r = rules_[n];
  if (part == "source" || part == "addpatch" || part == "addbank") {
    switch (r.source) {
      case Source::Trigger: return trigName(r.which);
      case Source::CvOut: return "CV " + std::to_string(r.which + 1) + " voltage";
      case Source::Key: return "Key " + noteName(r.which);
      case Source::Control: return "MIDI control " + std::to_string(r.which);
      default: return NOTHING;
    }
  }
  if (part == "which") return std::to_string(r.which);
  if (part == "level") return std::to_string(r.level);
  if (part == "n") return std::to_string(r.n);
  if (part == "when") return whenName(r, r.when);
  if (part == "only") return r.only == TRIG_NONE ? "Always" : trigName(r.only);
  if (part == "target") return targetName(r.target);
  if (part == "to") {
    const bool patch = r.target == Target::Patch;
    if (r.to == switcher::TO_NEXT) return patch ? "Next patch" : "Next bank";
    if (r.to == switcher::TO_PREV) return patch ? "Previous patch" : "Previous bank";
    const int i = r.to - switcher::TO_FIRST;
    if (!patch) return "Bank " + std::to_string(i + 1);
    return i < (int)bay_.size() ? bay_[i] : "Place " + std::to_string(i + 1);
  }
  return "";
}

// The rules as tiles, and a free one to add
void Rig::ruleTiles(bool banks, std::vector<Tile> &t) {
  int free = -1;
  for (int n = 0; n < switcher::RULES; n++) {
    const Rule &r = rules_[n];
    if (r.source == Source::None) {
      if (free < 0) free = n;
      continue;
    }
    if ((r.target != Target::Patch) != banks) continue;
    Tile x;
    x.id = mid('r', n, banks ? "bank" : "");
    x.title = rulePart(n, "source");
    const std::string when = whenName(r, r.when);
    if (r.when == When::Every) x.title += ", every " + std::to_string(r.n) + " times";
    else x.title += " " + std::string(1, (char)(when[0] + 32)) + when.substr(1);  // "Gate 3 goes on"
    x.value = rulePart(n, "to");
    x.sub = banks ? targetName(r.target) : "";
    if (r.only != TRIG_NONE) x.sub += (x.sub.empty() ? "" : ", ") + ("only while " + trigName(r.only));
    x.on = true;
    t.push_back(x);
  }
  if (free < 0) return;
  Tile x;
  x.id = mid('r', free, banks ? "bank" : "");
  x.title = banks ? "Switch banks by itself" : "Switch by itself";
  x.value = "Add a rule";
  x.then = mid('r', free, banks ? "addbank" : "addpatch");
  t.push_back(x);
}

std::vector<Tile> Rig::ruleDetail(int n, bool bank) {
  const Rule &r = rules_[n];
  std::vector<Tile> t;
  auto add = [&](Tile::Kind k, const char *part, const char *title) {
    Tile x;
    x.kind = k, x.id = mid('r', n, part), x.title = title, x.value = valueName(x.id);
    t.push_back(x);
  };
  if (r.source == Source::None) {
    add(Tile::Pick, bank ? "addbank" : "addpatch", "When");
    return t;
  }
  add(Tile::Pick, "source", "When");
  if (r.source == Source::Key) add(Tile::Number, "which", "Key");
  if (r.source == Source::Control) add(Tile::Number, "which", "Control number");
  add(Tile::Pick, "when", "What it does");
  if (r.source == Source::CvOut || r.source == Source::Control) add(Tile::Number, "level", "Level");
  if (r.when == When::Held || r.when == When::Every) add(Tile::Number, "n", r.when == When::Held ? "How long" : "How often");
  if (r.target != Target::Patch) add(Tile::Pick, "target", "Switches");
  add(Tile::Pick, "to", "Go to");
  add(Tile::Pick, "only", "Only while");
  Tile x;
  x.kind = Tile::Flip, x.id = mid('r', n, "remove"), x.title = "This rule", x.value = "Remove";
  t.push_back(x);
  return t;
}

// Sources: 1000 x Source + which one
std::vector<Choice> Rig::ruleChoices(int n, const std::string &part) {
  const Rule &r = rules_[n];
  std::vector<Choice> c;
  if (part == "source" || part == "addpatch" || part == "addbank") {
    c = triggers(r.source == Source::Trigger ? r.which : -1, -1);
    c.erase(c.begin());  // "Nothing"
    for (Choice &x : c) x.value += 1000 * (int)Source::Trigger;
    c.push_back({1000 * (int)Source::Key + 60, "One key", "Choose which", "Keys", r.source == Source::Key});
    c.push_back({1000 * (int)Source::Control + 1, "MIDI control", "A knob or the mod wheel", "Keys", r.source == Source::Control});
    for (int j = 0; j < NUM_OUT; j++)
      c.push_back({1000 * (int)Source::CvOut + j, "CV " + std::to_string(j + 1) + " voltage", jackText(j), "CV outs", r.source == Source::CvOut && r.which == j});
  } else if (part == "when") {
    for (int w = 0; w < (int)When::COUNT; w++) c.push_back({w, whenName(r, (When)w), "", "", (int)r.when == w});
  } else if (part == "only") {
    c = triggers(r.only, -1);
    c[0].text = "Always";
  } else if (part == "target") {
    for (Target t : {Target::Seq1, Target::Seq2, Target::AllBanks})
      c.push_back({targetChoice(t), targetName(t), t == Target::AllBanks ? "Both, and the drums" : "", "", r.target == t});
  } else if (part == "to") {
    const bool patch = r.target == Target::Patch;
    c.push_back({0, patch ? "Next patch" : "Next bank", "", ""});
    c.push_back({1, patch ? "Previous patch" : "Previous bank", "", ""});
    const int many = patch ? (int)bay_.size() : SEQ_BANKS;
    for (int i = 0; i < many; i++) c.push_back({i + 2, patch ? bay_[i] : "Bank " + std::to_string(i + 1), patch ? "Place " + std::to_string(i + 1) : "", ""});
    if (r.to >= many + 2) c.push_back({r.to, rulePart(n, "to"), "Empty", ""});
    for (Choice &x : c) x.on = x.value == r.to;
  }
  return c;
}

void Rig::chooseRule(int n, const std::string &part, int v) {
  Rule r = rules_[n];
  if (part == "source" || part == "addpatch" || part == "addbank") {
    if (r.source == Source::None) {
      r = Rule();
      r.target = part == "addbank" ? Target::Seq1 : Target::Patch;
    }
    const Source s = (Source)(v / 1000);
    if (s != r.source) r.level = s == Source::Control ? 64 : 10;
    r.source = s, r.which = (uint8_t)(v % 1000);
  } else if (part == "which") {
    r.which = (uint8_t)v;
  } else if (part == "level") {
    r.level = (int16_t)v;
  } else if (part == "n") {
    r.n = (uint8_t)v;
  } else if (part == "when") {
    if ((When)v != r.when) r.n = (When)v == When::Every ? 4 : 2;
    r.when = (When)v;
  } else if (part == "only") {
    r.only = (uint8_t)v;
  } else if (part == "target") {
    r.target = (Target)v;
  } else if (part == "to") {
    r.to = (uint8_t)v;
  } else if (part == "remove") {
    r = Rule();
  }
  if (!switcher::valid(r)) return;
  rules_[n] = r;
  const std::string key = "rule" + std::to_string(n + 1);
  for (auto &e : edits_)
    if (e.first == key) {
      e.second = switcher::toText(r);
      return;
    }
  edits_.push_back({key, switcher::toText(r)});
}

}  // namespace rig
