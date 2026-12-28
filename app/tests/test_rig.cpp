// Building a patch by tapping: rig.cpp against the firmware's own settings and patches.
#include <cmath>
#include <cstdio>
#include <random>
#include <set>

#include "presets.h"
#include "rig.h"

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
    if (!patchio::set(module, x.first, x.second)) return false;
  return patchio::toText(r.settings()) == patchio::toText(module);
}

int main() {
  static Rig r;
  static Settings module;
  Settings &s = r.settings();
  auto fresh = [&] { r.clear(), module.defaults(); };
  auto ok = [&](const Edits &e) { return !e.empty() && same(r, module, e); };

  // ---- a CV jack
  CHECK(r.grid("jacks").size() == 10 && r.grid("modules").size() == 8 && r.grid("gates").size() == 8 && r.grid("buttons").size() == 8);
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
  CHECK(ok(r.choose("m6.to", 8)) && s.voct[0] == VoctFunc::Mod6 && r.grid("jacks")[0].value == "CV 6 Wobble");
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
        if (c.empty() || (lit(c) != 1 && t.id.find(".mode") == std::string::npos)) std::printf("%s: %zu choices, %d on\n", t.id.c_str(), c.size(), lit(c)), wrong++;
      }
      if (t.kind == Tile::Number) {
        const Number n = r.number(t.id);
        CHECK(n.pos >= 0 && n.pos <= 1 && !n.text.empty());
      }
    }
  };
  auto all = [&] {
    for (const char *sec : {"jacks", "modules", "gates", "buttons"})
      for (const Tile &t : r.grid(sec)) visit(visit, t.id, 1);
    CHECK(r.grid("play").size() == 10);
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
      static const char *const SEC[] = {"jacks", "modules", "gates", "buttons"};
      auto g = r.grid(SEC[rnd() % 4]);
      auto t = r.detail(g[rnd() % g.size()].id);
      Tile x = t[rnd() % t.size()];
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
  std::printf("rig: %d checks, %d wrong\n", checks, wrong);
  return wrong ? 1 : 0;
}
