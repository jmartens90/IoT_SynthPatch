// The tuning tools for the phone app as JSON (toolview.h)
#include <cstdio>

#include "toolview.h"

int main() {
  ToolView v;
  v.title = "VCO \"calibration\"";
  v.top = 28, v.height = 121;
  v.texts.push_back({8, 30, col::TEXT, false, false, "Tune to C4"});
  v.texts.push_back({314, 68, col::GOOD, true, true, "+1.2 ct"});
  v.lines.push_back({"Input", "L", true});
  v.lines.push_back({"Start\nmeasuring", "", false});
  const std::string want =
      "{\"tool\":1,\"title\":\"VCO \\\"calibration\\\"\",\"w\":320,\"h\":121,\"texts\":[[8,2,\"Tune to C4\",\"text\",0,0],"
      "[314,40,\"+1.2 ct\",\"good\",1,1]],\"lines\":[[\"Input\",\"L\",1],[\"Start measuring\",\"\",0]]}";
  const bool ok = v.json(1) == want && ToolView().json(0) == "{\"tool\":0,\"title\":\"\",\"w\":320,\"h\":0,\"texts\":[],\"lines\":[]}";
  if (!ok) std::printf("%s\n", v.json(1).c_str());
  std::printf("toolview: %s\n", ok ? "ok" : "WRONG");
  return ok ? 0 : 1;
}
