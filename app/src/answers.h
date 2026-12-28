// answers.h - cuts the bytes that arrive over Bluetooth into answers. Plain C++, no Qt, so that
// tests/test_answers.cpp can check it. The module's side is firmware/driftlog/include/bleproto.h.
//
//   7 200 2431\n        question number, status (like HTTP), how many bytes follow
//   {"ch":[...          exactly that many bytes
#pragma once
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

struct Answer {
  int id = 0;
  int status = 0;
  std::string body;
};

class AnswerReader {
 public:
  static constexpr size_t MAX_BODY = 200000;

  // Bluetooth delivers pieces of about 20 to 244 bytes. Returns the answers that are complete now.
  std::vector<Answer> feed(const char *data, size_t n) {
    std::vector<Answer> done;
    buf_.append(data, n);
    for (;;) {
      if (!inBody_) {
        const size_t nl = buf_.find('\n');
        if (nl == std::string::npos) {
          if (buf_.size() > 64) buf_.clear();  // no first line is this long: rubbish
          return done;
        }
        const std::string head = buf_.substr(0, nl);
        buf_.erase(0, nl + 1);
        unsigned long bytes = 0;
        if (std::sscanf(head.c_str(), "%d %d %lu", &now_.id, &now_.status, &bytes) != 3 || bytes > MAX_BODY) continue;
        need_ = bytes;
        inBody_ = true;
      }
      if (buf_.size() < need_) return done;
      now_.body = buf_.substr(0, need_);
      buf_.erase(0, need_);
      inBody_ = false;
      done.push_back(now_);
    }
  }
  void reset() {
    buf_.clear();
    inBody_ = false;
  }

 private:
  std::string buf_;
  Answer now_;
  size_t need_ = 0;
  bool inBody_ = false;
};
