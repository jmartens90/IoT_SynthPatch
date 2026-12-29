// PC test for the thermal compensation: g++ -std=c++17 -Iinclude tools/test_thermal.cpp && ./a.out
#include "thermal.h"
using namespace thermal;
static int bad = 0;
#define CHECK(x) \
  if (!(x)) printf("FAILED line %d: %s\n", __LINE__, #x), bad++
static bool near(double a, double b, double e) { return std::fabs(a - b) < e; }

int main() {
  static Cal c;
  builtin(c);
  CHECK(!*check(c) && c.osc[0].error[0] == -4.61211f && near(c.osc[1].error[87], -8.78986, 1e-3) && c.osc[1].error[39] == 0);
  const Options opt;

  // C4 never gets table or temperature, only the reference
  Correction r = correct(c, opt, 0, 60, 10, 30);
  CHECK(r.fixed == 0 && r.thermal == 0 && near(r.volts(), -30 / 1200.0, 1e-7) && r.extrapolated && !r.edge);
  // Too high = less voltage. A0 at 18.5: table + -3.716761 * -3.25 * -5
  r = correct(c, opt, 0, 21, 18.5f, 0);
  CHECK(near(r.thermal, -3.716761 * -3.25 * -5, 1e-3) && near(r.total, -(-4.61211 - 60.397), 1e-2));
  r = correct(c, opt, 1, 108, 23.5f, NAN);
  CHECK(r.noReference && !r.extrapolated && near(r.volts(), 8.78986 / 1200, 1e-5));
  // between two keys, outside the piano, without a temperature, over the limit, at the edge
  const float a = correct(c, opt, 0, 70, 24, 0).total, b = correct(c, opt, 0, 71, 24, 0).total;
  CHECK(near(correct(c, opt, 0, 70.5f, 24, 0).total, (a + b) / 2, 1e-3));
  CHECK(correct(c, opt, 0, 20.5f, 24, 0).total == 0 && correct(c, opt, 0, 109, 24, 0).total == 0 && correct(c, opt, 2, 60, 24, 5).total == 0);
  r = correct(c, opt, 0, 21, NAN, 0);
  CHECK(r.noTemp && r.thermal == 0 && std::isnan(r.used) && near(r.total, 4.61211, 1e-3));
  Options o2;
  o2.limitCt = 20;
  r = correct(c, o2, 0, 21, 10, 0);
  CHECK(r.clipped && r.total == 20 && near(r.predicted(), -4.61211 - 163.07, 0.1));
  o2 = Options(), o2.beyond = false;
  r = correct(c, o2, 0, 21, 10, 0);
  CHECK(r.edge && r.extrapolated && r.used == c.trainLo);

  // exact: the answer fits itself. Error at the voltage we end up with + the correction = 0
  o2 = Options(), o2.exact = true;
  r = correct(c, o2, 0, 30, 15, -90);
  Correction q = correct(c, opt, 0, 30 + r.total / 100, 15, -90);
  CHECK(near(q.predicted() + r.total, 0, 1e-3) && r.exact && std::fabs(r.total - correct(c, opt, 0, 30, 15, -90).total) > 2);
  CHECK(near(correct(c, o2, 0, 30, 23.5f, 0).total, correct(c, opt, 0, 30, 23.5f, 0).total, 0.1));

  // CSV: out and in again gives the same table
  std::string text = CSV_HEAD;
  for (int i = 0; i < KEYS; i++) text += csvLine(c, i);
  static Cal d;
  CHECK(parse(text.c_str(), "a b,\"c", d).empty() && !strcmp(d.name, "a_b__c"));
  for (int o = 0; o < 2; o++)
    for (int i = 0; i < KEYS; i++) CHECK(near(d.osc[o].error[i], c.osc[o].error[i], 1e-5));
  CHECK(d.osc[1].scale == c.osc[1].scale && d.trainLo == c.trainLo && d.sum != c.sum);
  // everything that must be refused, and then d stays as it was
  const uint32_t was = d.sum;
  auto refuse = [&](std::string t, const char *what) {
    const std::string e = parse(t.c_str(), "x", d);
    if (e.find(what) == std::string::npos) printf("FAILED: wanted '%s', got '%s'\n", what, e.c_str()), bad++;
    CHECK(d.sum == was);
  };
  auto swap = [&](const char *from, const char *to) {
    std::string t = text;
    const size_t p = t.find(from);
    CHECK(p != std::string::npos);
    return t.replace(p, strlen(from), to);
  };
  refuse(text.substr(0, text.rfind("108,")), "1 of the 88");
  refuse(swap("22,A#0", "21,A#0"), "twice");
  refuse(swap("22,A#0", "20,A#0"), "21 to 108");
  refuse(swap("-4.61211", "nan"), "not a number");
  refuse(swap("-4.61211", ""), "not a number");
  refuse(swap("-4.61211", "1e9"), "300 cents");
  refuse(swap("60,C4,23.5,0,", "60,C4,23.5,3,"), "C4 itself");
  refuse(swap("60,C4,23.5", "60,C4,23"), "every line");
  refuse(swap("vco2_error_ct", "x"), "missing");
  refuse("", "88 of the 88");
  // a Dutch Excel: ; between the cells and a comma in the numbers, and \r\n
  std::string nl;
  for (char ch : text) nl += ch == ',' ? ';' : ch == '.' ? ',' : ch;
  for (size_t p = 0; (p = nl.find('\n', p)) != std::string::npos; p += 2) nl.insert(p, "\r");
  CHECK(parse(("\xEF\xBB\xBF" + nl).c_str(), "nl", d).empty() && near(d.osc[0].error[0], -4.61211, 1e-5));
  d.osc[0].error[3] += 1;
  CHECK(*check(d));

  // temperature: smoothing, glitch, sensor gone, how fast it goes
  Temperature t;
  uint32_t ms = 5000;
  CHECK(std::isnan(t.filtered(ms)) && std::isnan(t.rate()));
  for (int i = 0; i < 300; i++) t.add(true, 23 + (i & 1) * 0.02f, ms += 2000);
  CHECK(near(t.filtered(ms), 23.01, 0.002) && !strcmp(trend(t.rate()), "stable"));
  t.add(true, 40, ms += 2000);
  CHECK(near(t.filtered(ms), 23.01, 0.01) && near(t.raw(ms), 23.02, 0.03));
  for (int i = 0; i < 600; i++) t.add(true, 23 - i * 2 / 60.0f * 0.2f, ms += 2000);
  CHECK(near(t.rate(), -0.2, 0.01) && !strcmp(trend(t.rate()), "cooling"));
  CHECK(near(t.filtered(ms) - t.raw(ms), 0.2, 0.02));  // one minute behind
  const float last = t.filtered(ms);
  for (int i = 0; i < 100; i++) t.add(false, 0, ms += 2000);
  CHECK(std::isnan(t.raw(ms)) && t.filtered(ms) == last);
  CHECK(std::isnan(t.filtered(ms + 600000)));
  for (int i = 0; i < 6; i++) t.add(true, 5, ms += 2000);  // moved to a cold place while the sensor was away
  CHECK(t.filtered(ms) < last);
  if (!bad) printf("thermal ok\n");
  return bad != 0;
}
