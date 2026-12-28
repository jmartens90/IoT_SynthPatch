// The app's reader against the module's own bleproto.h: do they understand each other?
#include <algorithm>
#include <cstdio>

#include "answers.h"
#include "mdns.h"
#include "bleproto.h"

static int checks = 0, wrong = 0;
#define CHECK(c) (checks++, (c) ? 0 : (wrong++, std::printf("line %d: %s\n", __LINE__, #c)))

int main() {
  const std::string json(3000, 'x');
  const std::string all = bleproto::answerHead(0, 200, 0) + bleproto::answerHead(12, 200, json.size()) + json +
                          bleproto::answerHead(13, 409, 5) + "a\nb\nc";
  // Every size of piece, from byte by byte to everything at once
  for (size_t piece : {size_t(1), size_t(20), size_t(244), all.size()}) {
    AnswerReader r;
    std::vector<Answer> got;
    for (size_t i = 0; i < all.size(); i += piece)
      for (auto &a : r.feed(all.data() + i, std::min(piece, all.size() - i))) got.push_back(a);
    CHECK(got.size() == 3);
    if (got.size() != 3) continue;
    CHECK(got[0].id == 0 && got[0].status == 200 && got[0].body.empty());
    CHECK(got[1].id == 12 && got[1].body == json);
    CHECK(got[2].status == 409 && got[2].body == "a\nb\nc");  // new lines inside the bytes are fine
  }
  {  // half an answer, connection lost, then a new connection
    AnswerReader r;
    CHECK(r.feed("5 200 100\nhalf", 14).empty());
    r.reset();
    CHECK(r.feed("0 200 0\n", 8).size() == 1);
  }
  {  // finding the module on the network
    const std::string q = mdns::question("synthpatch");
    CHECK(q.size() == 12 + 1 + 10 + 1 + 5 + 1 + 4 && mdns::address(q.data(), q.size(), "synthpatch").empty());
    // an answer: another name first, then ours with a pointer to the ".local" of the first one
    std::string a("\0\0\x84\0\0\0\0\2\0\0\0\0", 12);
    a += std::string("\7printer\5local\0", 15) + std::string("\0\1\x80\1\0\0\0\x78\0\4\xc0\xa8\1\5", 14);
    a += std::string("\12SynthPatch\xc0\x14", 13) + std::string("\0\1\x80\1\0\0\0\x78\0\4\xc0\xa8\1\x14", 14);
    CHECK(mdns::address(a.data(), a.size(), "synthpatch") == "192.168.1.20");
    CHECK(mdns::address(a.data(), a.size(), "printer") == "192.168.1.5" && mdns::address(a.data(), a.size(), "other").empty());
    for (size_t n = 0; n < a.size(); n++) CHECK(mdns::address(a.data(), n, "synthpatch").empty());  // cut off somewhere
    std::string loop("\0\0\x84\0\0\0\0\1\0\0\0\0\xc0\x0c", 14);  // a name that points to itself
    CHECK(mdns::address(loop.data(), loop.size(), "synthpatch").empty());
  }
  {  // rubbish doesn't stop it
    AnswerReader r;
    CHECK(r.feed("hello\n1 200 99999999\n2 200 2\nok", 32).size() == 1);
  }
  {  // the questions the app asks are allowed by the module
    for (const char *q : {"1 GET /api/status", "2 GET /api/patches", "3 GET /api/presets", "4 POST /api/run?on=1",
                          "5 POST /api/mute?i=8", "6 POST /api/set?ch=1&mode=hold&lock=1", "7 POST /api/presets/load?i=3",
                          "8 POST /api/patches/load?name=My%20pad"}) {
      bleproto::Request r;
      CHECK(bleproto::parse(q, r) && bleproto::allowed(r));
    }
  }
  std::printf("answers: %d checks, %d wrong\n", checks, wrong);
  return wrong ? 1 : 0;
}
