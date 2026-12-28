// Test of the empty patch and the templates (include/templates.h). On a PC:
//   g++ -std=c++17 -Wall -Iinclude -I../synthpatch/lib/engine tools/test_templates.cpp -o /tmp/t && /tmp/t
#include <cstdio>

#include "templates.h"

using namespace patch;
static int checks = 0, wrong = 0;
#define CHECK(x) (checks++, (x) ? 0 : (wrong++, std::printf("line %d: %s\n", __LINE__, #x)))

static Settings a, b;

int main() {
  // whatever there was, Empty leaves no module, cable, sample or pitch
  a.defaults();
  for (int i = 0; i < NUM_OUT; i++) a.out[i].mode = OutMode::Wobble, a.port[i].jackMod = 3, a.port[i].retrig = 9;
  for (auto &m : a.mods) m.src = ModSrc::Gate1;
  a.seqPort[1].run = 2;
  a.midi.channel = 7;
  a.seq.steps = 41;
  CHECK(templates::start(a, "Empty"));
  for (int i = 0; i < NUM_OUT; i++) CHECK(a.out[i].mode == OutMode::Off && a.port[i].jackMod == JACK_NOTHING && !a.port[i].retrig);
  for (auto &m : a.mods) CHECK(m.src == ModSrc::Off);
  for (auto &p : a.pads) CHECK(!p.file[0]);
  CHECK(a.voct[0] == VoctFunc::Drift && a.voct[1] == VoctFunc::Drift && a.seqPort[1].run == TRIG_NONE);
  CHECK(a.midi.channel == 7 && a.seq.steps == 41);  // these stay

  // each line of each template is a setting that exists, with a value that fits
  for (const auto &t : templates::LIST) {
    CHECK(t.about[0] && std::string(t.name).size() < 24);
    const std::string text = t.text;
    for (size_t at = 0; at < text.size();) {
      const size_t end = text.find('\n', at), eq = text.find('=', at);
      CHECK(end != std::string::npos && eq < end);
      CHECK(patchio::set(b, text.substr(at, eq - at), text.substr(eq + 1, end - eq - 1)));
      at = end + 1;
    }
    CHECK(templates::start(a, t.name));
    if (text.find("mode=") != std::string::npos) {
      int modules = 0;
      for (const auto &o : a.out) modules += o.mode != OutMode::Off;
      CHECK(modules > 0);
    }
  }
  const std::string before = patchio::toText(a);
  CHECK(!templates::start(a, "Nothing like this") && patchio::toText(a) == before);
  std::printf("templates: %d checks, %d wrong\n", checks, wrong);
  return wrong ? 1 : 0;
}
