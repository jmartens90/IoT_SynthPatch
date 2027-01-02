// toolview.h - a tuning tool of the module (calibration, piano sweep, monitor, drift tests) as data,
// so that the phone app can show and use the page that is open on the module's own screen (v3.52).
//
// The tools themselves stay in ui.cpp, once. Canvas writes down the texts while the page is drawn,
// and the menu lines come along as name + value. Plain C++, tested with tools/test_toolview.cpp.
//
//   {"tool":1,"title":"VCO calibration","w":320,"h":121,
//    "texts":[[8,2,"1. Tune the VCO to C4 with its knob","text",0,0],...],     x, y, text, colour, big, right
//    "lines":[["Input","L",1],["Start measuring","",0],...]}                   name, value, 1 = a value to change
#pragma once
#include <cstdio>
#include <string>
#include <vector>

#include "canvas.h"

struct ToolView {
  struct Line {
    std::string label, value;
    bool editable;
  };
  std::string title;
  int top = 0, height = 0;  // the part above the menu lines, in pixels of the screen
  std::vector<Canvas::Written> texts;
  std::vector<Line> lines;

  static std::string quoted(const std::string &s) {
    std::string r = "\"";
    for (char c : s) {
      if (c == '"' || c == '\\') r += '\\';
      r += (unsigned char)c < ' ' ? ' ' : c;
    }
    return r + "\"";
  }
  static const char *colour(uint16_t c) {
    return c == col::GOOD ? "good" : c == col::WARN ? "warn" : c == col::BAD ? "bad" : c == col::DIM || c == col::LINE ? "dim" : "text";
  }
  std::string json(int tool) const {
    std::string j = "{\"tool\":" + std::to_string(tool) + ",\"title\":" + quoted(title) + ",\"w\":" + std::to_string(Canvas::W) +
                    ",\"h\":" + std::to_string(height) + ",\"texts\":[";
    for (size_t i = 0; i < texts.size(); i++) {
      const auto &t = texts[i];
      j += (i ? ",[" : "[") + std::to_string(t.x) + "," + std::to_string(t.y - top) + "," + quoted(t.text) + ",\"" + colour(t.colour) + "\"," +
           (t.big ? "1," : "0,") + (t.right ? "1]" : "0]");
    }
    j += "],\"lines\":[";
    for (size_t i = 0; i < lines.size(); i++)
      j += (i ? ",[" : "[") + quoted(lines[i].label) + "," + quoted(lines[i].value) + (lines[i].editable ? ",1]" : ",0]");
    return j + "]}";
  }
};
