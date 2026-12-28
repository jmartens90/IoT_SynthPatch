// rig.h - the patch as something you can build by tapping (the Build and Play pages).
//
// Everything on those pages is a tile. A tile has an id, and the id says what it is:
//
//   "j3"        CV jack 3          "m3"        module 3           "g2" "b2"   gate input 2, button 2
//   "va" "vb"   V/oct A and B      "c5"        internal cable 5
//   "m3.mode"   what module 3 does "m3.to"     where it goes      "g2.starts" what gate 2 starts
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

namespace rig {

struct Tile {
  enum Kind { Open, Pick, Several, Number, Flip };  // a page of tiles, one choice, on/off choices, a slider, on/off
  Kind kind = Open;
  std::string id, title, value, sub;
  bool on = false;    // in use
  std::string then;   // open this one right away too (an empty module: choose what it does)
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

  std::vector<Tile> grid(const std::string &section);  // "jacks", "modules", "gates", "buttons", "play"
  std::vector<Tile> detail(const std::string &id);
  std::string title(const std::string &id);
  std::vector<Choice> choices(const std::string &id);
  Number number(const std::string &id);

  Edits choose(const std::string &id, int value);  // a choice, or an on/off one: that one changes
  Edits flip(const std::string &id);
  Edits slide(const std::string &id, double pos);
  Edits nudge(const std::string &id, int steps);
  const std::string &problem() const { return problem_; }  // why choose() did nothing, "" = it did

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
  void moduleTiles(int m, std::vector<Tile> &t);
  void setMode(int m, patch::OutMode mode);
  std::vector<Choice> modes(int now) const;
  std::vector<Choice> triggers(int now, int self) const;
  std::vector<Choice> sources(int now, int self) const;

  patch::Settings s_;
  std::unordered_map<std::string, patchio::Field> index_;  // name -> where it is in s_
  Edits edits_;
  std::string problem_;
};

}  // namespace rig
