// rig_id.h - small helpers that rig.cpp, rig_seq.cpp and rig_curve.cpp share.
#pragma once
#include <cstdio>
#include <string>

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
  } else if (head.size() == 2 && std::string("jmgbcr").find(head[0]) != std::string::npos && head[1] >= '1' && head[1] <= '8') {
    r.kind = head[0];
    r.n = head[1] - '1';
  }
  return r;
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

}  // namespace rig
