// Building a patch by tapping: rig.cpp against the firmware's own settings and patches.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <set>

#include "presets.h"
#include "rig.h"
#include "templates.h"

using namespace patch;
using namespace rig;

static int checks = 0, wrong = 0;
#define CHECK(c) (checks++, (c) ? 0 : (wrong++, std::printf("line %d: %s\n", __LINE__, #c)))

static void loadPreset(Settings &s, const char *text) {
  s.defaults();
  for (int i = 0; i < NUM_OUT; i++) s.out[i].mode = OutMode::Off, s.out[i].trigger = (uint8_t)i;
  patchio::applyControls(s, text);
}
static const Tile *find(const std::vector<Tile> &t, const std::string &id) {
  for (const Tile &x : t)
    if (x.id == id) return &x;
  return nullptr;
}
static int lit(const std::vector<Choice> &c) {
  int n = 0;
  for (const Choice &x : c) n += x.on;
  return n;
}
// The module gets only the edits: does it then have the same settings as the app?
static bool same(Rig &r, Settings &module, const Edits &e) {
  for (const auto &x : e)
    if (x.first.rfind("rule", 0) == 0) {
      switcher::Rule rule;
      if (!switcher::fromText(x.second, rule)) return false;
    } else if (!patchio::set(module, x.first, x.second)) return false;
  return patchio::toText(r.settings()) == patchio::toText(module);
}

int main() {
  static Rig r;
  static Settings module;
  Settings &s = r.settings();
  auto fresh = [&] { r.clear(), module.defaults(); };
  auto ok = [&](const Edits &e) { return !e.empty() && same(r, module, e); };

  // ---- a CV jack
  CHECK(r.grid("jacks").size() == 10 && r.grid("gates").size() == 8 && r.grid("buttons").size() == 8);
  CHECK(r.grid("jacks")[2].value == "Envelope" && r.grid("jacks")[2].sub == "V/oct A" && r.grid("jacks")[6].then == "j5.mode");
  CHECK(ok(r.choose("j5.mode", (int)OutMode::Envelope)) && s.out[4].mode == OutMode::Envelope && s.out[4].trigger == TRIG_VOCTA);
  CHECK(find(r.detail("j5"), "out5.attack_ms") && find(r.detail("j5"), "out5.gate")->value == "V/oct A");
  CHECK(ok(r.choose("j5.mode", (int)OutMode::LfoGated)) && s.out[4].trigger == TRIG_NONE);
  CHECK(ok(r.flip("out5.sync")) && !find(r.detail("j5"), "out5.rate") && find(r.detail("j5"), "out5.div"));
  CHECK(ok(r.choose("j5.mode", 0)) && s.out[4].mode == OutMode::Off && s.port[4].jackMod == JACK_NOTHING && r.grid("jacks")[6].value == "Nothing");
  CHECK(ok(r.choose("j5.mode", (int)OutMode::Gate)) && s.port[4].jackMod == 4);

  // ---- a module that two jacks play: another function for one of them leaves the other alone
  fresh();
  CHECK(ok(r.choose("j6.plays", 0)) && r.grid("jacks")[7].value == "Envelope");
  CHECK(ok(r.choose("j1.mode", (int)OutMode::Fixed)) && s.out[0].mode == OutMode::Envelope && s.port[5].jackMod == 0 && s.port[0].jackMod != 0);
  CHECK(r.grid("jacks")[2].value == "Fixed V" && r.grid("jacks")[7].value == "Envelope");
  fresh();
  for (int m = 0; m < 8; m++) r.choose("m" + std::to_string(m + 1) + ".mode", (int)OutMode::Envelope);
  CHECK(!r.choose("j2.plays", 0).empty() && !r.choose("m2.to", 8).empty());  // module 2 to V/oct A, jack 2 plays module 1
  CHECK(r.choose("j2.mode", (int)OutMode::Gate).empty() && !r.problem().empty());

  // ---- Vinyl Pad: module 4 makes the pitch, CV 4 is free. CV 4 gets another empty module, and only CV 4 plays it
  for (const auto &p : presets::LIST)
    if (std::string(p.name) == "Vinyl Pad") loadPreset(s, p.text), loadPreset(module, p.text);
  CHECK(s.out[3].mode == OutMode::Wobble && r.grid("jacks")[5].value == "Nothing");
  CHECK(ok(r.choose("j4.mode", (int)OutMode::LfoGated)) && r.problem().empty() && s.out[3].mode == OutMode::Wobble);
  int lfos = 0;
  for (const Tile &t : r.grid("jacks")) lfos += t.value == "LFO";
  CHECK(lfos == 1 && r.grid("jacks")[5].value == "LFO");

  // ---- V/oct through a wobble
  fresh();
  CHECK(ok(r.choose("m6.mode", (int)OutMode::Wobble)) && std::fabs(s.out[5].depth - WOBBLE_DEPTH) < 1e-6);
  CHECK(ok(r.choose("m6.add", (int)ModSrc::PitchMidi1)) && s.mods[0].amount == 5 && s.mods[0].param == ModParam::Offset && s.mods[0].dst == 5);
  CHECK(ok(r.choose("m6.to", 8)) && s.voct[0] == VoctFunc::Mod6 && r.grid("jacks")[0].value == "Wobble");
  CHECK(find(r.detail("m6"), "c1")->title == "Cable to Signal" && find(r.detail("m6"), "out6.depth")->value == "± 15 ct");
  CHECK(ok(r.choose("c1.param", (int)ModParam::Depth)) && find(r.detail("c1"), "mod1.amount")->value == "+15 ct");
  CHECK(ok(r.choose("m6.mode", (int)OutMode::Quantizer)) && s.mods[0].src == ModSrc::Off);  // it has no depth
  CHECK(ok(r.choose("m6.to", 8)) && s.voct[0] == VoctFunc::Voice1);

  // ---- gates and buttons
  fresh();
  CHECK(r.grid("gates")[2].value == "Nothing" && !r.grid("gates")[2].on);
  CHECK(ok(r.choose("g3.starts", 0)) && s.out[0].trigger == 2 && r.grid("gates")[2].value == "Starts CV 1 Envelope");
  CHECK(ok(r.choose("b3.starts", 0)) && s.out[0].trigger == TRIG_BTN1 + 2 && r.grid("gates")[2].value == "Nothing");
  CHECK(ok(r.choose("b3.starts", 0)) && s.out[0].trigger == TRIG_NONE);
  CHECK(ok(r.choose("btn3.func", (int)BtnFunc::Transpose)) && find(r.detail("b3"), "btn3.semis")->value == "+12");
  CHECK(ok(r.nudge("btn3.semis", -5)) && find(r.detail("b3"), "btn3.semis")->value == "+7");

  // ---- numbers
  CHECK(ok(r.slide("out1.attack_ms", 1)) && r.number("out1.attack_ms").text == "10.00 s" && r.number("out1.attack_ms").pos == 1);
  CHECK(ok(r.slide("out1.attack_ms", 0)) && r.number("out1.attack_ms").text == "1 ms" && r.number("out1.attack_ms").title == "CV 1 Envelope: Attack");
  CHECK(ok(r.nudge("out1.attack_ms", 1)) && r.number("out1.attack_ms").text == "2 ms");
  CHECK(ok(r.slide("clock.bpm", 0.5)) && r.number("clock.bpm").text == "160 BPM" && r.number("clock.bpm").title == "Tempo");
  CHECK(ok(r.nudge("out1.sustain", 1)) && r.number("out1.sustain").text == "61 %");

  // ---- a new module from a list: a cable from a new LFO, and V/oct through a new wobble
  fresh();
  CHECK(ok(r.choose("m1.add", 1000 + (int)OutMode::LfoGated)) && s.mods[0].dst == 0 && r.grid("jacks").back().title == "Extra" && r.grid("jacks").back().value == "LFO");
  CHECK(r.grid("jacks").back().sub == "Moves CV 1 Envelope" && find(r.detail("c1"), r.grid("jacks").back().id));
  const VoctFunc before = s.voct[0];
  CHECK(ok(r.choose("va.plays", 1000 + (int)OutMode::Wobble)) && voctModule(s.voct[0]) >= 0 && r.grid("jacks")[0].value == "Wobble");
  CHECK(s.mods[1].src == ModSrc::PitchMidi1 && s.mods[1].dst == voctModule(s.voct[0]) && s.mods[1].amount == 5);
  const int wob = voctModule(s.voct[0]);
  CHECK(ok(r.choose("va.plays", (int)before)) && s.out[wob].mode == OutMode::Off && s.mods[1].src == ModSrc::Off);  // cleaned up

  // ---- the sequencers
  fresh();
  CHECK(ok(r.setStep(0, 0, 2, 61, 0)) && r.steps(0, 0)[2].note == 61 && r.steps(0, 0).size() == 8);
  CHECK(ok(r.setStep(0, 0, 3, 61, SEQ_TIE)) && r.steps(0, 0)[3].tied && !r.steps(0, 0)[2].tied);
  CHECK(ok(r.slide(Rig::stepsKey(0, 4), 1)) && r.steps(0, 4).size() == 64 && ok(r.setStep(0, 4, 63, 40, 14)) && r.steps(0, 4)[63].vel == 14);
  CHECK(r.bankEmpty(1, 2) && (r.copyBank(0, 4), r.canPaste()) && ok(r.pasteBank(1, 2)) && r.steps(1, 2)[63].note == 40 && !r.bankEmpty(1, 2));
  CHECK(ok(r.clearBank(1, 2)) && r.bankEmpty(1, 2) && r.title(Rig::stepsKey(1, 2)) == "Steps in bank 3");
  s.voct[0] = module.voct[0] = VoctFunc::Voice1, s.voct[1] = module.voct[1] = VoctFunc::Voice2;
  CHECK(ok(r.choose("va.plays", (int)VoctFunc::Seq1)) && r.heard(0));

  // ---- rules
  auto rule = [&](const Edits &e) { return e.size() == 1 ? e[0].first + "=" + e[0].second : std::string(); };
  r.setBay({"Round Bass", "Vinyl Pad"});
  CHECK(r.grid("patchrules").size() == 1 && r.grid("patchrules")[0].then == "r1.addpatch");
  CHECK(rule(r.choose("r1.addpatch", 1002)) == "rule1=1,2,10,0,2,62,0,0" && r.grid("patchrules")[0].title == "Gate 3 goes on" && r.grid("patchrules")[0].value == "Next patch");
  CHECK(rule(r.choose("r1.to", 3)) == "rule1=1,2,10,0,2,62,0,3" && find(r.detail("r1"), "r1.to")->value == "Vinyl Pad");
  CHECK(!r.choose("r1.when", 4).empty() && find(r.detail("r1"), "r1.n")->value == "4 times" && rule(r.nudge("r1.n", 4)) == "rule1=1,2,10,4,8,62,0,3");
  CHECK(!r.choose("r1.only", TRIG_BTN1 + 1).empty() && r.grid("patchrules")[0].sub == "only while Button 2");
  CHECK(!r.choose("r2.addbank", 2004).empty() && find(r.grid("seq1"), "r2.bank")->title == "CV 5 voltage goes above" && r.grid("patchrules").size() == 2);
  CHECK(!r.slide("r2.level", 0.4).empty() && r.number("r2.level").text == "4.0 V" && r.number("r2.level").title == "Level");
  CHECK(!r.flip("r1.remove").empty() && r.grid("patchrules").size() == 1);

  // ---- drawings
  fresh();
  const Curve env = r.curve("j1");
  CHECK(env.y.size() > 100 && env.parts.size() == 4 && env.parts[0].id == "out1.attack_ms" && env.y.front() == 0 && env.y.back() < 0.01f);
  CHECK(r.curve("j5").y.empty() && r.curve("g1").y.empty());

  // ---- every built-in patch, every page: the names are there, and each choice list shows what is on now
  std::mt19937 rnd(7);
  auto visit = [&](auto &&self, const std::string &id, int depth) -> void {
    const auto tiles = r.detail(id);
    CHECK(!tiles.empty());
    std::set<std::string> ids;
    for (const Tile &t : tiles) {
      CHECK(!t.title.empty() && ids.insert(t.id).second);
      if (t.kind == Tile::Open && depth) self(self, t.id, depth - 1);
      if (t.kind != Tile::Open && r.title(t.id) == t.id) std::printf("no title: %s\n", t.id.c_str()), wrong++;
      if (t.kind == Tile::Pick) {
        const auto c = r.choices(t.id);
        if (c.empty() || (lit(c) != 1 && t.id.find(".mode") == std::string::npos && t.id.find(".add") == std::string::npos)) std::printf("%s: %zu choices, %d on\n", t.id.c_str(), c.size(), lit(c)), wrong++;
      }
      if (t.kind == Tile::Number) {
        const Number n = r.number(t.id);
        CHECK(n.pos >= 0 && n.pos <= 1 && !n.text.empty());
      }
    }
  };
  auto all = [&] {
    for (const char *sec : {"jacks", "gates", "buttons", "patchrules", "seq1", "seq2"})
      for (const Tile &t : r.grid(sec)) {
        CHECK(t.title.find("odule") == std::string::npos && t.value.find("odule") == std::string::npos && t.sub.find("odule") == std::string::npos);
        if (t.kind == Tile::Open) visit(visit, t.id, 1);
        if (t.curve.empty()) continue;
        const Curve c = r.curve(t.curve);
        for (float y : c.y) CHECK(y >= 0 && y <= 1);
        for (const auto &p : c.parts) CHECK(p.from >= 0 && p.to > p.from && p.to <= 1.001f && !p.text.empty() && r.title(p.id) != p.id);
      }
    CHECK(r.grid("settings").size() == 12);
  };
  for (const auto &p : presets::LIST) {
    loadPreset(module, p.text);
    r.clear();
    patchio::forEachField(module, [&](const char *k, const patchio::Field &fd) { r.load(k, patchio::valueText(fd)); });
    r.loaded();
    CHECK(patchio::toText(s) == patchio::toText(module));
    all();
    // tap around at random: what the module gets is always what the app shows
    for (int k = 0; k < 300; k++) {
      static const char *const SEC[] = {"jacks", "gates", "buttons", "patchrules", "seq1", "seq2"};
      auto g = r.grid(SEC[rnd() % 6]);
      Tile x = g[rnd() % g.size()];
      std::vector<Tile> t;
      if (x.kind == Tile::Open) t = r.detail(x.id), x = t[rnd() % t.size()];
      if (x.kind == Tile::Open) t = r.detail(x.id), x = t[rnd() % t.size()];
      Edits e;
      if (x.kind == Tile::Flip) e = r.flip(x.id);
      else if (x.kind == Tile::Number) e = rnd() % 2 ? r.slide(x.id, (rnd() % 101) / 100.0) : r.nudge(x.id, rnd() % 2 ? 1 : -1);
      else {
        const auto c = r.choices(x.id);
        if (!c.empty()) e = r.choose(x.id, c[rnd() % c.size()].value);
      }
      if (!same(r, module, e)) {
        std::printf("%s after %s\n", p.name, x.id.c_str()), wrong++;
        break;
      }
      if (k % 20 == 0) all();
    }
  }
  // ---- the board (rig_board.cpp)
  auto cab = [&](const std::string &from, const std::string &to) {
    for (const Cable &c : r.cables())
      if (c.from == from && c.to == to) return c.id;
    return std::string();
  };
  auto has = [&](const std::string &id) {
    for (const Node &n : r.nodes())
      if (n.id == id) return true;
    return false;
  };
  auto empty = [&](const char *t) {
    module.defaults(), templates::start(module, t), r.setLoose({});
    r.clear();
    patchio::forEachField(module, [&](const char *k, const patchio::Field &fd) { r.load(k, patchio::valueText(fd)); });
    r.loaded();
  };
  empty("Empty");
  CHECK(r.nodes().empty() && r.cables().empty());
  // a MIDI voice, by hand
  CHECK(same(r, module, r.add("keys")) && r.newNode() == "k1" && has("k1") && r.cables().empty());
  CHECK(ok(r.add("m3")) && r.newNode() == "m1" && r.cables().empty() && s.out[0].trigger == TRIG_NONE);
  CHECK(ok(r.connect("k1", "va")) && s.voct[0] == VoctFunc::Voice1);
  CHECK(ok(r.connect("k1", "m1")) && s.out[0].trigger == TRIG_MIDI1);
  CHECK(ok(r.connect("m1", "j1")) && s.port[0].jackMod == 0 && r.cables().size() == 3);
  CHECK(cab("k1", "va") == "va" && cab("k1", "m1") == "out1.gate" && cab("m1", "j1") == "j1");
  // an LFO into it moves the decay, a second cable from the same one is refused
  CHECK(ok(r.add("m2")) && r.newNode() == "m8" && ok(r.connect("m8", "m1")) && cab("m8", "m1") == "c1" && s.mods[0].param == ModParam::Decay);
  CHECK(r.connect("m8", "m1").empty() && !r.problem().empty());
  // the pitch through a Wobble
  CHECK(ok(r.add("m17")));
  const std::string wb = r.newNode();
  CHECK(ok(r.connect("k1", wb)) && ok(r.connect(wb, "va")) && cab(wb, "va") == "va" && s.voct[0] >= VoctFunc::Mod1);
  CHECK(ok(r.choose("out1.gate", TRIG_VOCTA)) && cab("k1", "m1") == "out1.gate");  // V/oct A = still those keys
  // a direct cable to a jack, and out again. The block stays
  CHECK(ok(r.connect("g3", "j2")) && cab("g3", "j2") == "j2" && ok(r.cut("j2")) && cab("g3", "j2").empty());
  CHECK(ok(r.cut("va")) && s.voct[0] == VoctFunc::Drift && has(wb) && ok(r.remove(wb)) && !has(wb) && has("k1"));
  // what can't be
  for (auto x : {std::make_pair("m1", "m1"), std::make_pair("j1", "m1"), std::make_pair("m1", "g1"), std::make_pair("g1", "va"), std::make_pair("m1", "k1")})
    CHECK(r.connect(x.first, x.second).empty() && !r.problem().empty());
  CHECK(ok(r.add("m13")) && ok(r.connect("g1", r.newNode())));
  {
    const std::string l = r.newNode();
    CHECK(ok(r.connect("g2", l)) && s.rhythm[l[1] - '1'].inB == 1 && s.out[l[1] - '1'].trigger == 0);
  }
  CHECK(ok(r.add("seq")) == false && r.newNode() == "q1" && ok(r.connect("g4", "q1")) && s.seqPort[0].run == 3);
  CHECK(ok(r.connect("g5", "q1")) && s.seqPort[0].reset == 4 && ok(r.cut("seq.run")) && s.seqPort[0].run == TRIG_NONE);
  // ---- what a cable does there (rig_ports.cpp)
  auto pick = [&](const std::string &id, const char *name) {  // choose by name, as on the screen
    for (const Choice &c : r.choices(id))
      if (c.text == name) return ok(r.choose(id, c.value));
    return false;
  };
  auto shows = [&](const std::string &id, const std::string &title, const std::string &value, bool cable = false) {
    for (const Tile &t : r.ports(id, cable))
      if (t.title == title && t.value == value) return true;
    return false;
  };
  empty("Empty");
  r.add("seq"), CHECK(ok(r.connect("g4", "q1")) && ok(r.connect("g5", "q1")));
  CHECK(shows("q1", "From Gate 4", "Run") && shows("q1", "From Gate 5", "Reset") && shows("g4", "To Sequencer", "Run"));
  CHECK(pick("in:seq.reset", "Next bank") && s.seqBank[0].next == 4 && s.seqPort[0].reset == TRIG_NONE);
  CHECK(pick("in:seq.run", "Next bank") && s.seqBank[0].next == 4 && s.seqPort[0].run == TRIG_NONE && s.join[0].to == joins::inOf("seq.next") + 1);  // both
  CHECK(shows("q1", "From Gate 4", "Next bank") && shows("q1", "From Gate 5", "Next bank") && cab("g4", "q1") == "join1.src");
  CHECK(pick("in:join1.src", "Run") && s.seqPort[0].run == 3 && !s.join[0].to);
  CHECK(ok(r.connect("q1", "j5")));
  CHECK(shows("q1", "To CV 5", "Gate"));
  CHECK(pick("out:j5", "Pitch"));
  CHECK(shows("j5", "From Sequencer", "Pitch"));
  CHECK(s.extra[4].jackKind == (uint8_t)JackKind::Value && s.extra[4].jackSrc == (uint8_t)ModSrc::PitchSeq1);
  CHECK(ok(r.connect("q1", "va")) && shows("q1", "To V/oct A", "Pitch") && r.choices("out:va").size() == 1);
  CHECK(ok(r.add("m3")));
  r.add("keys");
  {
    const std::string e = "m1";
    CHECK(ok(r.connect("k1", e)) && shows(e, "From Keys", "Trigger") && pick("in:out1.gate", "Restart") && s.port[0].retrig == TRIG_MIDI1 + 1 && s.out[0].trigger == TRIG_NONE);
    CHECK(pick("out:out1.retrig", "Velocity") && s.port[0].retrig == 0 && s.mods[0].src == ModSrc::Vel1 && shows("c1", "Takes", "Velocity", true));
    CHECK(pick("in:c1", "Sustain") && s.mods[0].param == ModParam::Sustain && shows("c1", "Does", "Sustain", true));
    CHECK(pick("out:c1", "Gate") && s.mods[0].src == ModSrc::Off && s.out[0].trigger == TRIG_MIDI1);
    CHECK(ok(r.connect(e, "j1")) && pick("out:j1", "Inverted") && s.port[0].jackOut == 1);
    CHECK(ok(r.connect(e, "q1")) == false);  // an envelope is no trigger by itself
    CHECK(pick("in:j1", "Run") == false && r.choices("in:nothing").empty() && r.choose("out:nothing", 1).empty());
  }
  // ---- more than one cable into an input: the first one is the setting, the others are joins
  empty("Empty");
  CHECK(ok(r.add("m3")) && ok(r.connect("g1", "m1")) && ok(r.connect("g2", "m1")) && ok(r.connect("b3", "m1")));
  CHECK(s.out[0].trigger == 0 && cab("g2", "m1") == "join1.src" && cab("b3", "m1") == "join2.src" && shows("m1", "From Button 3", "Trigger"));
  CHECK(r.connect("g2", "m1").empty() && !r.problem().empty());
  CHECK(pick("in:join2.src", "Restart") && s.port[0].retrig == TRIG_BTN1 + 2 + 1 && !s.join[1].to);
  CHECK(ok(r.cut("out1.gate")) && s.out[0].trigger == 1 && !s.join[0].to && cab("g2", "m1") == "out1.gate");
  CHECK(ok(r.connect("g5", "m1")) && ok(r.remove("m1")) && !s.join[0].to && !has("m1"));
  r.add("seq");
  for (const char *g : {"g1", "g2", "g3", "g4"}) CHECK(ok(r.connect(g, "q1")));
  CHECK(s.seqPort[0].run == 0 && s.seqPort[0].reset == 1 && cab("g3", "q1") == "join1.src" && cab("g4", "q1") == "join2.src");
  CHECK(ok(r.remove("q1")) && !s.join[0].to && !s.join[1].to && s.seqPort[0].run == TRIG_NONE);
  // ---- the sounds
  empty("Empty");
  r.setSounds({"kick", "snare 2"}, {"ok", "not enough memory"});
  CHECK(r.detail("sm").size() == 8 && r.detail("sm")[0].value == "Empty" && r.choices("p1.file").size() == 3 && r.freePad() == 0);
  CHECK(ok(r.choose("p1.file", 1)) && !std::strcmp(s.pads[0].file, "kick") && s.voct[0] == VoctFunc::Samples && r.freePad() == 1);
  CHECK(pick("p2.file", "snare 2") && r.detail("sm")[1].sub == "not enough memory" && r.detail("p2").size() == 10 && has("sm"));
  CHECK(ok(r.connect("sm", "j8")) && s.extra[7].jackKind == (uint8_t)JackKind::Samples && s.pads[1].out == 5);
  CHECK(ok(r.connect("sm", "j7")) && s.extra[7].jackKind == 0 && audioJack(s) == 6 && cab("sm", "j7") == "j7");
  CHECK(pick("pad2.out", "V/oct B") && s.voct[1] == VoctFunc::Samples && s.pads[1].out == 1);
  CHECK(shows("sm", "From Gate 2", "2 snare 2: Play it") && ok(r.choose("in:pad2.trig", 14)) && s.padFx[1].src[PAD_IN_DRIVE] == (uint8_t)ModSrc::Gate2);
  CHECK(r.number("pad2.decay").text == "Whole sound" && r.number("pad2.semis").title == "snare 2: Pitch");
  CHECK(ok(r.putSound(2, "from my phone")) && r.choices("p3.file")[1].value == -1 && r.choices("p3.file")[1].on);
  CHECK(ok(r.choose("p1.file", 0)) && !s.pads[0].file[0] && r.freePad() == 0);
  // every template and every ready patch: each cable has two ends, and pulling all of them out works
  auto board = [&](const char *name) {
    const auto n = r.nodes();
    std::set<std::string> ids;
    for (const Node &x : n) {
      CHECK(ids.insert(x.id).second && !x.title.empty() && !r.about(x.id).empty() && x.depth <= 3);
      for (const Tile &t : r.basics(x.id)) CHECK(!t.title.empty() && !t.value.empty());
      size_t ends = 0;
      for (const Cable &c : r.cables()) ends += (c.from == x.id) + (c.to == x.id);
      const auto ports = r.ports(x.id);
      CHECK(ports.size() == ends);
      for (const Tile &t : ports) {
        int on = 0;
        for (const Choice &c : r.choices(t.id)) on += c.on;
        CHECK(!t.value.empty() && !r.title(t.id).empty() && (t.kind != Tile::Pick || on == 1));
        if (t.kind == Tile::Pick && on != 1) std::printf("%s: %s of %s has %d chosen\n", name, t.id.c_str(), x.id.c_str(), on);
      }
    }
    for (const Cable &c : r.cables())
      for (const std::string &e : {c.from, c.to})
        if (!ids.count(e) && !std::strchr("gjvt", e[0])) std::printf("%s: cable %s ends at %s\n", name, c.id.c_str(), e.c_str()), wrong++;
  };
  for (const auto &t : templates::LIST) {
    empty(t.name), board(t.name);
    CHECK(!*t.text == r.cables().empty() || !std::strcmp(t.name, "Drum sampler"));
  }
  for (const auto &p : presets::LIST) {
    loadPreset(module, p.text), r.setLoose({}), r.clear();
    patchio::forEachField(module, [&](const char *k, const patchio::Field &fd) { r.load(k, patchio::valueText(fd)); });
    r.loaded(), board(p.name);
    for (const Cable &c : r.cables()) CHECK(same(r, module, r.cut(c.id)));
    if (!r.cables().empty()) std::printf("%s: %s stays\n", p.name, r.cables()[0].id.c_str()), wrong++;
    for (const Node &n : r.nodes()) CHECK(same(r, module, r.remove(n.id)));
    if (!r.nodes().empty()) std::printf("%s: %s stays\n", p.name, r.nodes()[0].id.c_str()), wrong++;
  }
  // ---- firmware 3.60: 16 modules. An older one doesn't send "out9.mode", and then 8 is the most
  for (const bool now : {true, false}) {
    module.defaults(), r.setLoose({}), r.clear();
    patchio::forEachField(module, [&](const char *k, const patchio::Field &fd) {
      const std::string key = k;
      if (now || !(key.rfind("out9.", 0) == 0 || (key.rfind("out1", 0) == 0 && key[4] != '.'))) r.load(k, patchio::valueText(fd));
    });
    r.loaded();
    for (const Node &n : r.nodes()) CHECK(same(r, module, r.remove(n.id)));
    int made = 0;
    for (int k = 0; k < 20; k++) {
      const Edits e = r.add("m" + std::to_string((int)OutMode::Envelope));
      CHECK(e.empty() == !r.problem().empty() && same(r, module, e));
      made += !e.empty();
    }
    CHECK(made == (now ? 16 : 8) && r.problem().find(now ? "All 16" : "All 8") == 0);
    if (!now) continue;
    CHECK(same(r, module, r.connect("m12", "j3")) && jackModule(module.port[2].jackMod) == 11);
    CHECK(same(r, module, r.connect("m12", "va")) && voctModule(module.voct[0]) == 11);
    CHECK(same(r, module, r.connect("m16", "m10")) && moduleOfSrc(module.route(0).src) == 15 && module.route(0).dst == 9);
    CHECK(!cab("m16", "m10").empty() && !cab("m12", "j3").empty());
    board("16 modules");
    CHECK(same(r, module, r.remove("m12")) && module.module(11).mode == OutMode::Off && cab("m12", "j3").empty());
  }
  // connect, cut, add and remove at random
  empty("Empty");
  for (int k = 0; k < 6000; k++) {
    std::vector<std::string> ids = {"g1", "g8", "j1", "j4", "j7", "va", "vb", "t32"};
    for (const Node &n : r.nodes()) ids.push_back(n.id);
    const auto c = r.cables();
    const auto &kinds = Rig::kinds();
    const int what = rnd() % 10;
    Edits e;
    if (what < 3) e = r.add(kinds[rnd() % kinds.size()].what);
    else if (what < 8) e = r.connect(ids[rnd() % ids.size()], ids[rnd() % ids.size()]);
    else if (what < 9 && !c.empty()) {
      const Cable x = c[rnd() % c.size()];
      e = r.cut(x.id);
      CHECK(cab(x.from, x.to) != x.id);
    } else if (rnd() % 2) e = r.remove(ids[rnd() % ids.size()]);
    else if (!c.empty()) {  // let a cable do something else: it stays between the same two blocks
      const Cable x = c[rnd() % c.size()];
      const std::string id = (rnd() % 2 ? "in:" : "out:") + x.id;
      const auto can = r.choices(id);
      if (!can.empty()) {
        const Choice &v = can[rnd() % can.size()];
        e = r.choose(id, v.value);
        CHECK((e.empty() || r.problem().empty()) && !cab(x.from, x.to).empty());
        CHECK(v.on == false || e.empty());
      }
    }
    if (!same(r, module, e)) {
      std::printf("board: the module has something else after step %d\n", k), wrong++;
      break;
    }
    if (k % 100 == 0) board("random");
  }
  std::printf("rig: %d checks, %d wrong\n", checks, wrong);
  return wrong ? 1 : 0;
}
