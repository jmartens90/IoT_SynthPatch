// bleproto.h - what the app and the module say to each other over Bluetooth (v3.50).
// Plain C++ (no Arduino code), tested on a PC with tools/test_bleproto.cpp.
//
// The app sends one line per question, the module answers each one:
//
//   app:     0 PIN 123456\n                        first the code from the module's screen
//   module:  0 200 0\n
//   app:     7 GET /api/status\n
//   module:  7 200 2431\n{"ch":[...                number, status, how many bytes follow, the bytes
//
// The statuses are the ones of HTTP: 200 = ok, 401 = code first, 403 = wrong code or not allowed,
// 429 = too many wrong codes, 502 = the web part of the module didn't answer.
//
// The questions are the addresses of the web page. So everything exists only once in the firmware,
// and a button in the app does exactly what the same button on the web page does.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace bleproto {

// Bluetooth delivers pieces of at most ~244 bytes: this glues them together to whole lines.
class LineReader {
 public:
  static constexpr size_t MAX = 512;

  // Returns the lines that are complete now
  std::vector<std::string> feed(const char *data, size_t n) {
    std::vector<std::string> lines;
    for (size_t i = 0; i < n; i++) {
      if (data[i] == '\n') {
        if (!tooLong_) lines.push_back(buf_);
        reset();
      } else if (buf_.size() < MAX) {
        if (data[i] != '\r') buf_ += data[i];
      } else {
        tooLong_ = true;  // forget this line, go on with the next
      }
    }
    return lines;
  }
  void reset() {
    buf_.clear();
    tooLong_ = false;
  }

 private:
  std::string buf_;
  bool tooLong_ = false;
};

struct Request {
  int id = 0;
  std::string verb;    // GET, POST or PIN
  std::string target;  // the address, or the code
};

// "7 GET /api/status" -> Request. false = not a request
inline bool parse(const std::string &line, Request &r) {
  const size_t a = line.find(' ');
  const size_t b = a == std::string::npos ? a : line.find(' ', a + 1);
  if (b == std::string::npos || a == 0 || a > 6) return false;
  for (size_t i = 0; i < a; i++)
    if (line[i] < '0' || line[i] > '9') return false;
  r.id = std::atoi(line.c_str());
  r.verb = line.substr(a + 1, b - a - 1);
  r.target = line.substr(b + 1);
  if (r.verb != "GET" && r.verb != "POST" && r.verb != "PIN") return false;
  if (r.target.empty()) return false;
  for (char c : r.target)
    if (c <= ' ' || c > '~') return false;  // a space or a control character would break the HTTP request
  return true;
}

// Only what the app needs. Not here on purpose: erasing, updating and WiFi passwords, because this goes
// over the air without encryption. (/api/wifi gives the names of the networks, never a password.)
inline bool allowed(const Request &r) {
  static const char *const GETS[] = {"/api/status", "/api/patches", "/api/presets", "/api/patch",
                                     "/api/setlist", "/api/rules", "/api/tool", "/api/wifi",
                                     "/api/samples", "/api/log"};
  static const char *const POSTS[] = {"/api/set",          "/api/run",          "/api/mute",
                                      "/api/patch",        "/api/patch/start",  "/api/patches/new",  "/api/patches/save",
                                      "/api/patches/load", "/api/presets/load", "/api/setlist/edit",
                                      "/api/setlist/step", "/api/rules",        "/api/tool",
                                      "/api/seqbank",      "/api/wifi/scan",   "/api/samples/play"};
  const std::string path = r.target.substr(0, r.target.find('?'));
  if (r.verb == "GET")
    for (const char *p : GETS)
      if (path == p) return true;
  if (r.verb == "POST")
    for (const char *p : POSTS)
      if (path == p) return true;
  return false;
}

// The one question that must come over the encrypted way (blelink.cpp): a new WiFi network with its password.
inline bool allowedSecret(const Request &r) { return r.verb == "POST" && r.target.compare(0, 14, "/api/wifi/add?") == 0; }

// Is the code right? After 5 wrong ones it takes a minute before the next try, so trying all
// 900,000 codes would take months.
class Lock {
 public:
  int tryCode(const std::string &code, const std::string &right, uint32_t nowMs) {
    if (wrong_ >= TRIES) {
      if (nowMs - since_ < WAIT_MS) return 429;
      wrong_ = 0;
    }
    if (!right.empty() && code == right) {
      wrong_ = 0;
      open_ = true;
      return 200;
    }
    open_ = false;
    if (++wrong_ >= TRIES) since_ = nowMs;
    return 403;
  }
  void close() { open_ = false; }  // disconnected. The wrong tries still count
  bool open() const { return open_; }

 private:
  static constexpr int TRIES = 5;
  static constexpr uint32_t WAIT_MS = 60000;
  int wrong_ = 0;
  uint32_t since_ = 0;
  bool open_ = false;
};

// The question for our own web server. HTTP/1.0: the answer then comes in one piece and the
// connection closes at the end.
inline std::string httpRequest(const Request &r) {
  return r.verb + " " + r.target + " HTTP/1.0\r\nHost: localhost\r\nContent-Length: 0\r\n\r\n";
}

// Splits "HTTP/1.0 200 OK\r\n...\r\n\r\nbody". Returns the status (502 = no good answer), body = where it starts
inline int httpStatus(const char *data, size_t n, size_t &body) {
  body = n;
  if (n < 12 || std::memcmp(data, "HTTP/1.", 7) != 0) return 502;
  for (size_t i = 0; i + 3 < n; i++)
    if (std::memcmp(data + i, "\r\n\r\n", 4) == 0) {
      body = i + 4;
      const int code = std::atoi(std::string(data + 9, 3).c_str());
      return code >= 100 ? code : 502;
    }
  return 502;
}

inline std::string answerHead(int id, int status, size_t bytes) {
  return std::to_string(id) + " " + std::to_string(status) + " " + std::to_string(bytes) + "\n";
}

}  // namespace bleproto
