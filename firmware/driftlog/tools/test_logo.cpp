// g++ -std=c++17 -Iinclude tools/test_logo.cpp -o /tmp/t && /tmp/t
#include <cstdio>

#include "logo_svg.h"
#include "logo.h"

static int checks = 0, wrong = 0;
#define CHECK(c) (checks++, (c) ? 0 : (wrong++, std::printf("line %d: %s\n", __LINE__, #c)))

int main() {
  for (const char *p = BRAND_NAME; *p; p++) {  // every letter of the name can be drawn
    logo::Drawing d;
    if (*p != ' ') CHECK(logo::letter(*p >= 'a' ? *p - 32 : *p, d) > 0 && !d.empty());
  }
  float w;
  for (const logo::Line &l : logo::words(BRAND_NAME, w))
    for (const logo::Pt &q : l) CHECK(q.x >= -0.01f && q.x <= w + 0.01f && q.y >= -0.01f && q.y <= 1.01f);
  CHECK(std::atoi(NAME_W) == (int)std::ceil(w * 20));  // logo_svg.h is made again after a change of the name
  for (const logo::Line &l : logo::shack())
    for (const logo::Pt &q : l) CHECK(q.x > -2 && q.x < 102 && q.y > -2 && q.y < 102);
  std::printf("%d checks, %d wrong\n", checks, wrong);
  return wrong != 0;
}
