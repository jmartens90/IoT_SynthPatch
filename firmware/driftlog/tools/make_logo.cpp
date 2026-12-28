// Writes the logo and the name as SVG paths, for the web pages and the phone app. Run it after a change of
// include/logo.h or include/brand.h:
//   g++ -std=c++17 -Iinclude tools/make_logo.cpp -o /tmp/make_logo && /tmp/make_logo > include/logo_svg.h
#include <cstdio>
#include <cmath>

#include "brand.h"
#include "logo.h"

static void path(const char *name, const logo::Drawing &d, float scale) {
  printf("#define %s \"", name);
  for (const logo::Line &l : d)
    for (size_t i = 0; i < l.size(); i++) printf("%s%g %g", i ? "L" : "M", std::round(l[i].x * scale * 10) / 10 + 0.0, std::round(l[i].y * scale * 10) / 10 + 0.0);
  printf("\"\n");
}

int main() {
  float w;
  const logo::Drawing name = logo::words(BRAND_NAME, w);
  printf("// Made by tools/make_logo.cpp from logo.h and brand.h. Don't change it here.\n#pragma once\n#include \"brand.h\"\n");
  printf("// In a square of 100 x 100\n");
  path("LOGO_PATH", logo::shack(), 1);
  printf("// The name: 20 high and NAME_W wide, plus 2 around it for the thickness of the lines\n");
  path("NAME_PATH", name, 20);
  printf("#define NAME_W \"%d\"\n", (int)std::ceil(w * 20));
  printf("#define NAME_BOX \"-2 -2 %d 24\"\n", (int)std::ceil(w * 20) + 4);
  printf("// Both together for the top of a web page. The text next to it is for people who can't see it\n");
  printf("#define BRAND_SVG \"<svg class=logo viewBox='-4 -4 108 108' aria-hidden=true><path d='\" LOGO_PATH \"'/></svg>\" \\\n");
  printf("  \"<svg class=name viewBox='\" NAME_BOX \"' role=img aria-label='\" BRAND_NAME \"'><path d='\" NAME_PATH \"'/></svg>\"\n");
  printf("#define BRAND_CSS \".logo,.name{fill:none;stroke:currentColor;stroke-linecap:round;stroke-linejoin:round;vertical-align:middle}\" \\\n");
  printf("  \".logo{height:32px;stroke-width:4;margin:5px 9px 5px 0}.name{height:14px;stroke-width:2.6}\"\n");
}
