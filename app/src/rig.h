// rig.h - the patch as something you can build by tapping (the Build, Patch bay and Sequencer pages).
//
// Everything on those pages is a tile. A tile has an id, and the id says what it is:
//
//   "j3"        CV jack 3          "m3"        module 3           "g2" "b2"   gate input 2, button 2
//   "r1"        rule 1, that switches a patch or a sequencer bank (switcher.h)
//   "va" "vb"   V/oct A and B      "c5"        internal cable 5
//   "m3.mode"   what module 3 does "m3.to"     where it goes      "g2.starts" what gate 2 starts
//   Module numbers are only in here, never on the screen: there a module is called after the jack it plays.
//   "out3.rate" any other id is a setting of the firmware itself (patchio.h)
//
// The page asks for the tiles of a page (grid, detail), and when you tap one for its choices or its number.
// Every change comes back as Edits: the settings to send to the module.
//
// The names, limits and rules come from the firmware's own patch.h and patchio.h. So a new kind of module
// shows up here too when the app is built again. No Qt in here: tests/test_rig.cpp tries it on a PC.
#pragma once
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "patch.h"
#include "patchio.h"
#include "switcher.h"

namespace rig {

struct Tile {
  enum Kind { Open, Pick, Several, Number, Flip };  // a page of tiles, one choice, on/off choices, a slider, on/off
  Kind kind = Open;
  std::string id, title, value, sub;
  bool on = false;    // in use
  std::string then;   // open this one right away too (an empty jack: choose what it does)
  std::string curve;  // draw the voltage of this one in the tile, "" = no drawing
  std::string tint;   // its colour, as on the web page: "lfo", "env", "gate"... (Main.qml), "" = none
};

// How the voltage of a module moves, as a line to draw. y: 0 = `lo` volts, 1 = `hi` volts.
struct Curve {
  struct Part {  // a piece of the drawing you can tap to change it
    std::string id, name, text;
    float from, to;  // 0..1 along the drawing
  };
  std::vector<float> y;
  float lo = 0, hi = 10;
  std::vector<Part> parts;
};

struct Step {  // one step of a sequencer
  int note = 0, vel = 0;  // 0 = rest; vel 1..14, 0 = normal
  bool tied = false;      // the note before goes on
};

struct Choice {
  int value;
  std::string text, sub, group;
  bool on = false;
};

struct Number {
  std::string title, text;
  double pos = 0;  // where the slider is, 0..1
};

using Edits = std::vector<std::pair<std::string, std::string>>;  // setting -> new value

class Rig {
 public:
  Rig();
  Rig(const Rig &) = delete;  // index_ points into s_
  Rig &operator=(const Rig &) = delete;

  void clear();
  bool load(const std::string &key, const std::string &value);  // one setting from the module
  void loaded();                                                // that was the last one

  std::string tintOf(const std::string &id) const;     // the colour of what is on the screen
  std::vector<Tile> grid(const std::string &section);  // "jacks", "gates", "buttons", "settings", "seq1", "seq2", "patchrules"
  std::vector<Tile> detail(const std::string &id);
  std::string title(const std::string &id);
  std::vector<Choice> choices(const std::string &id);
  Number number(const std::string &id);

  Edits choose(const std::string &id, int value);  // a choice, or an on/off one: that one changes
  Edits flip(const std::string &id);
  Edits slide(const std::string &id, double pos);
  Edits nudge(const std::string &id, int steps);
  const std::string &problem() const { return problem_; }  // why choose() did nothing, "" = it did

  // ---- the drawing of a jack ("j3") or a module ("m3"). Without a line: nothing to draw
  Curve curve(const std::string &id);

  // ---- the sequencers: q = 0 or 1, bank = 0..7, step = 0..63 (rig_seq.cpp)
  std::vector<Step> steps(int q, int bank);
  bool bankEmpty(int q, int bank) { return patch::bankEmpty(s_, q, bank); }
  bool heard(int q) const;  // does anything in this patch play it?
  static std::string stepsKey(int q, int bank);  // the setting with the length of that bank
  Edits setStep(int q, int bank, int step, int note, int vel);
  void copyBank(int q, int bank);
  bool canPaste() const { return !clip_.empty(); }
  Edits pasteBank(int q, int bank);
  Edits clearBank(int q, int bank);

  // ---- the rules. They are not in the patch, the module keeps them apart. An edit of rule 3 is called "rule3"
  bool loadRule(int i, const std::string &text);
  void setBay(std::vector<std::string> names) { bay_ = std::move(names); }  // for "go to patch 2"

  patch::Settings &settings() { return s_; }

 private:
  struct Range {
    double min, max, step;
    bool log;
  };
  bool put(const std::string &key, double v);
  double get(const std::string &key) const;
  Range range(const std::string &key) const;
  std::string valueName(const std::string &key);
  Tile setting(const std::string &key, const std::string &title);

  int moduleOf(int jack) const;      // the module that CV jack plays, -1 = none
  std::vector<int> jacksOf(int m) const;
  bool used(int m, int butNotByJack) const;
  bool usedInside(int m) const;
  int freeModule(int best) const;
  std::string moduleName(int m) const;   // "CV 3 LFO"
  std::string jackText(int jack) const;  // "Envelope", "Copy of V/oct A"
  std::string starts(int trig) const;
  std::string trigName(int trig) const;      // TRIG_NAMES, and "CV 3 LFO high" for a module
  std::string sourceName(int src) const;     // the same for MOD_SRC_NAMES
  std::string voctName(int o) const;
  std::string moves(int m) const;            // what a module without a jack is for
  int newModule(patch::OutMode mode);        // an empty module gets this function, -1 = none free
  std::vector<Tile> seqTiles(int q);
  void ruleTiles(bool banks, std::vector<Tile> &t);
  std::vector<Tile> ruleDetail(int n, bool bank);
  std::string rulePart(int n, const std::string &part) const;
  std::vector<Choice> ruleChoices(int n, const std::string &part);
  void chooseRule(int n, const std::string &part, int v);
  void putText(const std::string &key);      // the edit for a setting that was changed in s_
  void putBank(int q, int bank);
  void moduleTiles(int m, std::vector<Tile> &t);
  void setMode(int m, patch::OutMode mode);
  std::vector<Choice> modes(int now) const;
  std::vector<Choice> triggers(int now, int self) const;
  std::vector<Choice> sources(int now, int self) const;

  patch::Settings s_;
  std::unordered_map<std::string, patchio::Field> index_;  // name -> where it is in s_
  Edits edits_;
  std::string problem_;
  switcher::Rule rules_[switcher::RULES];
  std::vector<std::string> bay_;
  std::vector<Step> clip_;  // the copied bank
};

}  // namespace rig
