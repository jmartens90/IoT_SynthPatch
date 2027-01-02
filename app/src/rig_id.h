// rig_id.h - small helpers that the rig*.cpp files share.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "patch.h"

namespace rig {

inline const std::string NOTHING = "Nothing";

// ---------------------------------------------------------------- ids
// "m3.mode" -> kind 'm', n = 2 (counted from 0), part = "mode"
struct Id {
  char kind = 0;
  int n = 0;
  std::string part;
};
inline Id parse(const std::string &id) {
  Id r;
  const size_t dot = id.find('.');
  const std::string head = id.substr(0, dot);
  if (dot != std::string::npos) r.part = id.substr(dot + 1);
  if (head == "va" || head == "vb") {
    r.kind = 'v';
    r.n = head[1] - 'a';
  } else if (head.size() >= 2 && head.size() <= 3 && std::string("jmgbcrd").find(head[0]) != std::string::npos) {
    int n = 0;
    for (size_t i = 1; i < head.size(); i++) n = head[i] >= '0' && head[i] <= '9' ? n * 10 + head[i] - '0' : 1000;
    if (n >= 1 && n <= (head[0] == 'm' ? patch::NUM_MODULES : head[0] == 'c' ? patch::NUM_MODS : 8)) r.kind = head[0], r.n = n - 1;
  }
  return r;
}
inline int numOf(const std::string &id) { return std::atoi(id.c_str() + 1); }  // "m12" -> 12
// "out12.rate" -> 11, "mod3.src" -> 2: which one a setting belongs to. -1 = no number there
inline int whose(const std::string &key) {
  const int n = key.size() > 3 && key[3] >= '1' && key[3] <= '9' ? std::atoi(key.c_str() + 3) : 0;
  return n <= (key.rfind("out", 0) == 0 ? patch::NUM_MODULES : key.rfind("mod", 0) == 0 ? patch::NUM_MODS : 8) ? n - 1 : -1;
}
inline std::string mid(char kind, int n, const char *part = "") {
  return std::string(1, kind) + (kind == 'v' ? (n ? "b" : "a") : std::to_string(n + 1)) + (*part ? "." : "") + part;
}
inline std::string fmt(const char *f, double v) {
  char b[32];
  std::snprintf(b, sizeof b, f, v);
  return b;
}
inline std::string noteName(int midi) {  // 60 -> "C4"
  static const char *const N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  return N[midi % 12] + std::to_string(midi / 12 - 1);
}

inline bool ends(const std::string &s, const std::string &tail) {
  return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

// ---------------------------------------------------------------- what a cable can move in a module (rig.cpp)
const char *paramName(patch::OutMode m, patch::ModParam p);
std::vector<patch::ModParam> paramsOf(patch::OutMode m);  // the usual one first
struct Amount {
  const char *unit;
  double max, start;
};
Amount amountOf(patch::OutMode m, patch::ModParam p);
inline bool isDrum(int trig) { return trig >= patch::TRIG_DSEQ1 && trig < patch::TRIG_DSEQ1 + patch::NUM_PADS; }
bool isPort(const std::string &id);  // "in:..." or "out:...", an end of a cable (rig_ports.cpp)

}  // namespace rig
