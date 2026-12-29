// rig.h - the patch as something you can build by tapping (the Build, Patch bay and Sequencer pages).
//
// Everything on those pages is a tile. A tile has an id, and the id says what it is:
//
//   "j3"        CV jack 3          "m3"        module 3           "g2" "b2"   gate input 2, button 2
//   "r1"        rule 1, that switches a patch or a sequencer bank (switcher.h)
//   "va" "vb"   V/oct A and B      "c5"        internal cable 5
//   "m3.mode"   what module 3 does "m3.to"     where it goes      "g2.starts" what gate 2 starts
//   Module numbers are only in here, never on the screen: there a module is called after the jack it plays.
//   "sm" "p4"   the samples, sound 4  "in:seq.run" "out:j2"   an end of a cable (rig_ports.cpp)
//   "out3.rate" any other id is a setting of the firmware itself (patchio.h)
//
// The page asks for the tiles of a page (grid, detail), and when you tap one for its choices or its number.
// Every change comes back as Edits: the settings to send to the module.
//
// The names, limits and rules come from the firmware's own patch.h and patchio.h. So a new kind of module
// shows up here too when the app is built again. No Qt in here: tests/test_rig.cpp tries it on a PC.
#pragma once
#include <set>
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

// ---- the board of the Build page (rig_board.cpp): blocks with cables between them, like on the web page.
// The ids of its blocks:
//   "g3" "j3" "va" "t32" "t33"   the jacks of the panel: gate in, CV out, V/oct, audio in L and R
//   "m3"                         one of the 16 modules (8 before firmware 3.60)
//   "k1".."k4"  a MIDI voice     "q1" "q2"  a sequencer     "b3"  a button     "sm"  the samples
//   "t80"       another trigger, by its number in patch.h (a clock)
//   "s10"       another value, by its ModSrc (the mod wheel)
struct Node {
  std::string id, title, sub, tint, curve;
  bool in = false, out = false;  // can a cable go in, come out
  int depth = 0;                 // 0 = a source, 1 = fed by one, 2...: the row it starts in
  int jack = -1;                 // 0..7: above this CV jack is a good place
};
struct Cable {
  std::string id, from, to, tint;
};
struct Kind {  // something you can add
  std::string what, name, about, tint;
  bool simple = false;  // false = only with Advanced on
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

  // ---- the board. Every change gives Edits, problem() says why there are none
  std::vector<Node> nodes();       // without the jacks
  std::vector<Cable> cables();
  static const std::vector<Kind> &kinds();
  Edits add(const std::string &what);  // a new block without cables, newNode() is its id
  const std::string &newNode() const { return new_; }
  Edits remove(const std::string &node);
  Edits connect(const std::string &from, const std::string &to);
  Edits cut(const std::string &cable);
  std::vector<Tile> basics(const std::string &node);  // the few settings you use most
  std::string nodeTitle(const std::string &id);
  std::string about(const std::string &node);         // one line of help
  std::vector<Tile> ports(const std::string &id, bool cable = false);  // what each cable of a block does, or the two ends of one cable
  // blocks that you added and that no cable uses yet: the module doesn't know about those
  const std::set<std::string> &loose() const { return loose_; }
  void setLoose(std::set<std::string> l) { loose_ = std::move(l); }
  std::unordered_map<std::string, std::string> values() const;  // of all settings, for Undo
  std::string value(const std::string &key) const;              // of one
  void restore(const Edits &old);                               // put these back as they were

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

  // ---- the samples: 8 sounds from the SD card
  void setSounds(std::vector<std::string> files, std::vector<std::string> states);  // what is on the card; "ok" or a problem per pad
  Edits putSound(int pad, const std::string &file);  // "" = take it out
  int freePad() const;                               // -1 = all 8 are in use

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

  std::string trigNode(int trig) const;   // the block that this trigger comes from
  std::string srcNode(int src) const;
  std::string voctNode(int o) const;      // who plays the notes of V/oct A or B, also through a module
  bool addCable(const std::string &from, int src, int m, patch::ModParam p, double amount);
  void drop(const std::string &cable);

  struct Signal {  // what can come out of a block. TRIG_NONE and 0 = it doesn't have that
    int trig = patch::TRIG_NONE, src = 0, vel = 0;
  };
  Signal signal(const std::string &from) const;  // (rig_board.cpp)
  Signal carries(const Cable &c) const;
  bool findCable(const std::string &port, Cable &c);
  int trigOf(const std::string &key) const;
  void putTrig(const std::string &key, int trig);
  // More than one cable into a trigger input (joins.h). Those extra cables are called "join1.src" ... "join12.src"
  std::string inputOf(const std::string &cable) const;  // the setting of the input it goes into
  bool addTrig(const std::string &key, int trig);       // next to the cables that are there
  void settle();                                        // after a change: joins::tidy()
  Edits choose1(const std::string &id, int value);
  std::vector<Choice> inChoices(const Cable &c), outChoices(const Cable &c), portChoices(const std::string &id);
  void chooseIn(const Cable &c, int v);
  void chooseOut(const Cable &c, int v);
  void choosePort(const std::string &id, int v);
  std::string portTitle(const std::string &id);

  std::vector<Tile> soundTiles(), soundDetail(int pad);
  std::vector<Choice> soundChoices(int pad) const;
  void chooseSound(int pad, int v);
  void setSound(int pad, const std::string &file);
  void soundJacks(int out);
  void soundsOut();  // (rig_board.cpp)

  patch::Settings s_;
  std::set<std::string> loose_;
  std::string new_;
  std::unordered_map<std::string, patchio::Field> index_;  // name -> where it is in s_
  Edits edits_;
  std::string problem_;
  int modules_ = patch::FIRST_MODULES, routes_ = patch::FIRST_MODS;  // 16 and 24 from firmware 3.60 on
  bool manyCables_ = false;  // the module can do that (firmware 3.58 or newer)
  switcher::Rule rules_[switcher::RULES];
  std::vector<std::string> bay_;
  std::vector<Step> clip_;  // the copied bank
  std::vector<std::string> sounds_, soundStates_;
};

}  // namespace rig
