// The app's reader against the module's own bleproto.h: do they understand each other?
#include <algorithm>
#include <cstdio>

#include "answers.h"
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
