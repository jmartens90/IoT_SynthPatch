// g++ -std=c++17 -Iinclude tools/test_bleproto.cpp -o test_bleproto && ./test_bleproto
#include <cstdio>

#include "../include/bleproto.h"
using namespace bleproto;

static int bad = 0, n = 0;
#define CHECK(x) (n++, (x) ? 0 : (bad++, std::printf("line %d: %s\n", __LINE__, #x)))

int main() {
  {  // pieces become lines
    LineReader r;
    CHECK(r.feed("7 GET /a", 8).empty());
    auto l = r.feed("pi\r\n8 GET /b\n9", 14);
    CHECK(l.size() == 2 && l[0] == "7 GET /api" && l[1] == "8 GET /b");
    CHECK(r.feed(" x\n", 3).at(0) == "9 x");
    std::string big(2000, 'a');
    CHECK(r.feed(big.data(), big.size()).empty());
    l = r.feed("a\nok\n", 5);
    CHECK(l.size() == 1 && l[0] == "ok");
  }
  Request q;
  CHECK(parse("7 GET /api/status", q) && q.id == 7 && q.verb == "GET" && q.target == "/api/status");
  for (const char *s : {"", "7", "7 GET", "7 GET ", "x GET /a", " GET /a", "7 PUT /a", "7 GET /a HTTP/1.1", "7 GET /a\r", "12345678 GET /a", "-1 GET /a"})
    CHECK(!parse(s, q));
  {  // a WiFi password only over the encrypted way, and nothing else there
    auto both = [](const char *s, bool secret) { Request r; return parse(s, r) && (secret ? allowedSecret(r) : allowed(r)); };
    CHECK(both("1 POST /api/wifi/add?ssid=a&pass=b", true) && !both("1 POST /api/wifi/add?ssid=a&pass=b", false));
    CHECK(!both("1 GET /api/wifi/add?ssid=a", true) && !both("1 POST /api/wifi/forget?ssid=a", true) && !both("1 GET /api/status", true));
    CHECK(both("1 GET /api/wifi", false) && both("1 POST /api/wifi/scan", false) && !both("1 POST /api/wifi/forget?ssid=a", false));
  }
  auto ok = [](const char *s) { Request r; return parse(s, r) && allowed(r); };
  CHECK(ok("1 GET /api/status") && ok("1 POST /api/set?ch=0&mode=hold") && ok("1 POST /api/presets/load?i=2"));
  CHECK(ok("1 GET /api/patch?short=1") && ok("1 POST /api/patch?brief=1&out1.mode=3") && ok("1 POST /api/patches/save?name=a%20b"));
  CHECK(ok("1 GET /api/tool") && ok("1 POST /api/tool?line=Start%20measuring") && ok("1 POST /api/rules?i=1&v=1,2") && ok("1 POST /api/setlist/edit?at=0") && !ok("1 POST /api/setlist"));
  CHECK(!ok("1 POST /api/patches/delete?name=a") && !ok("1 POST /api/patches/upload?name=a"));
  CHECK(ok("1 GET /api/log?from=0") && ok("1 GET /api/samples") && ok("1 POST /api/samples/play?pad=1") && !ok("1 POST /api/samples/delete?name=a"));
  CHECK(!ok("1 GET /wifi") && !ok("1 POST /api/wifi/add?ssid=a") && !ok("1 POST /api/erase") && !ok("1 POST /api/rescue"));
  CHECK(!ok("1 GET /api/set?ch=0") && !ok("1 POST /api/status") && !ok("1 GET /api/status/x") && !ok("1 PIN 123456"));
  {
    Lock k;
    CHECK(!k.open() && k.tryCode("", "", 0) == 403 && !k.open());  // no code made yet = nobody gets in
    CHECK(k.tryCode("123456", "123456", 0) == 200 && k.open());
    k.close();
    CHECK(!k.open());
    for (int i = 0; i < 5; i++) CHECK(k.tryCode("1", "123456", 1000) == 403);
    CHECK(k.tryCode("123456", "123456", 60000) == 429 && !k.open());
    k.close();  // connecting again doesn't help
    CHECK(k.tryCode("123456", "123456", 60999) == 429);
    CHECK(k.tryCode("123456", "123456", 61000) == 200 && k.open());
    CHECK(k.tryCode("0", "123456", 61000) == 403 && !k.open());
  }
  {
    std::string a = "HTTP/1.0 409 Conflict\r\nContent-Type: text/plain\r\n\r\nno signal";
    size_t b = 0;
    CHECK(httpStatus(a.data(), a.size(), b) == 409 && a.substr(b) == "no signal");
    CHECK(httpStatus(a.data(), 30, b) == 502 && b == 30);
    CHECK(httpStatus("", 0, b) == 502 && b == 0);
    CHECK(httpStatus("HTTP/1.0 200 OK\r\n\r\n", 19, b) == 200 && b == 19);
  }
  CHECK(answerHead(7, 200, 12) == "7 200 12\n");
  std::printf("bleproto: %d checks, %d wrong\n", n, bad);
  return bad != 0;
}
