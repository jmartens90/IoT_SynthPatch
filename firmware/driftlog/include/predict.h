// How will a cold oscillator go on warming up, when nobody can measure it any more? (v3.70)
//
// An oscillator that was switched off is cold inside, whatever the sensor says. Then it is too low and its octaves are
// too wide, and both go away while it warms up. How much depends on how long it was off, but that time is not needed:
// the first C2, C4 and C6 already tell it. The octave error at that moment (x, in ct per octave) is the thermometer.
// Not C4 itself: that one also moves when you turn the tuning knob.
//
//   octaves(t) = own error + per degree x temperature + warm-up(t, x)        pitch(t) the same, but only how it CHANGES
//
// The kinds of warm-up, from simple to complicated:
//   Temperature    none
//   Single         x * a * e^(-t/T)                         pitch and octaves each have their own T
//   Double         x * (a * e^(-t/fast) + b * e^(-t/slow))
//   Double+state   the same, and the mix of fast and slow also depends on x: after a short break only the outside is cold
//   Curve          x * a line through 15 points
//   Combined       Double, and the oscillator also follows the temperature of the room slowly
//   Equilibrium    (v3.72) looks at the other end: where will it stop? See below
//
// Equilibrium does not ask how cold it was, but how far it still has to go: the last measured C4 and octaves, minus what
// they are when it is warm. Of that distance a part is left after u seconds, and that part is a learned line through 15
// points. There is a line for every moment at which the measuring may have stopped. It gives the best result after ten
// minutes, but it must know what a warm C4 is, so the tuning knob may not be turned after the learning. knob() sees that.
//
// Everything here is ON TOP of the correction that is used now (thermal.h: table, trim, coefficient, C4). So what
// that one does already is never done twice. It learns from whole tests (Track), and must prove itself on a test that it
// never saw. Only maths, tested with tools/test_predict.cpp. src/models.cpp reads the files.
#pragma once
#include "adaptsim.h"

namespace predict {
using adaptive::OSCS;
using adaptive::REF;
constexpr int SESSIONS = 8;  // that it can learn from in one go

// ---------------------------------------------------------------- one test, in short: only how pitch and octaves moved
struct Point {
  float on;       // seconds since power on. In a test that began long after that it counts on from there
  float c, v;     // temperature of the sensor, and the value: ct (pitch) or ct per octave
  uint8_t scale;  // 1 = octaves, 0 = pitch
  uint8_t pure = 0;  // octaves from C2 and C6 only, like a three-point test uses them. Other notes give a slightly different number
};
struct Track {
  static constexpr int ROOM = 480;
  uint32_t session;
  uint8_t warm;         // 1 = the warm-up is in it (we know when the power came on, and it began within 10 minutes after that)
  uint8_t interrupted;  // how often the firmware restarted in the middle. That is no new start
  uint8_t state;        // startup::State at the beginning
  int n[OSCS];
  float x[OSCS];        // the first octave error, NAN = not measured
  Point p[OSCS][ROOM];
  void clear() { memset((void *)this, 0, sizeof *this), x[0] = x[1] = NAN; }
  void add(int o, const Point &q) {
    if (n[o] == ROOM) {  // full: from now on half as many
      for (int i = 0; i < ROOM / 2; i++) p[o][i] = p[o][2 * i + (i & 1)];  // (+ i & 1: or only one of the two sorts might stay)
      n[o] = ROOM / 2;
    }
    p[o][n[o]++] = q;
  }
};
// Makes a Track out of the notes of any test: A/B, warm-up or three-point
class Collector {
 public:
  // t->warm must be filled in. Without it the time counts from the first note
  // pitchOnly: it used another table, so its octaves can't be compared. C4 without correction can: no table is in that
  void begin(Track *t, bool pitchOnly = false) {
    t_ = t, pitchOnly_ = pitchOnly, zero_ = NAN, last_ = -1, over_ = false;
    for (Osc &o : o_) o = Osc();
  }
  // The power was off in the middle: what comes after that is another warm-up, and nobody measured its beginning
  void power() { over_ = true; }
  bool over() const { return over_; }
  void row(const models::Row &r, float sensorC) {
    Osc &s = o_[r.o];
    double on = t_->warm ? r.onS : r.t;
    if (std::isnan(zero_)) zero_ = t_->warm ? 0 : on;
    on -= zero_;
    if (on < last_ - 60) over_ = true;  // (the clock since power on began again)
    last_ = std::max(last_, on);
    if (over_ || !std::isfinite(on) || !std::isfinite(r.raw)) return;
    if (r.key != REF) {
      if (std::isfinite(r.comp) && std::isfinite(r.refCt) && std::isfinite(s.ct) && s.n < NOTES) s.note[s.n++] = {on, (r.key - REF) / 12.0f, (float)r.comp + r.refCt};
      return;
    }
    if (std::isfinite(sensorC)) t_->add(r.o, {(float)on, sensorC, (float)r.raw, 0});
    if (pitchOnly_) return;
    // The notes since the last C4, without what C4 did meanwhile. What is left grows with the octaves
    for (int i = 0; i < s.n && std::isfinite(s.ct) && on > s.on; i++) {
      const Note &q = s.note[i];
      const double y = q.ct - (s.ct + (r.raw - s.ct) * (q.on - s.on) / (on - s.on)), x = q.oct;
      s.k++, s.x += x, s.y += y, s.xx += x * x, s.xy += x * y, s.t += q.on, s.lo = std::min(s.lo, q.oct), s.hi = std::max(s.hi, q.oct);
    }
    s.n = 0, s.ct = (float)r.raw, s.on = on;
    if (s.k < 2 || s.hi - s.lo < 3.9f) return;  // (an A/B test needs some more groups of twelve)
    const float slope = (float)((s.xy - s.x * s.y / s.k) / (s.xx - s.x * s.x / s.k)), at = (float)(s.t / s.k);
    if (std::isfinite(sensorC) && std::fabs(slope) < adaptive::MAX_SCALE) {
      if (std::isnan(t_->x[r.o])) t_->x[r.o] = slope;
      t_->add(r.o, {at, sensorC, slope, 1, (uint8_t)(s.k == 2 && s.lo == -2 && s.hi == 2)});
    }
    const float ct = s.ct;
    s = Osc(), s.ct = ct, s.on = on;
  }

 private:
  static constexpr int NOTES = 16;
  struct Note {
    double on;
    float oct, ct;
  };
  struct Osc {
    Note note[NOTES];
    int n = 0, k = 0;
    float ct = NAN, lo = 99, hi = -99;
    double on = 0, x = 0, y = 0, xx = 0, xy = 0, t = 0;
  };
  Track *t_ = nullptr;
  double zero_ = NAN, last_ = -1;
  bool over_ = false, pitchOnly_ = false;
  Osc o_[OSCS];
};

// ---------------------------------------------------------------- the model of one oscillator
enum Kind : uint8_t { TEMPERATURE, SINGLE, DOUBLE, STATE, CURVE, COMBINED, EQUILIBRIUM, KINDS };
constexpr const char *KIND_NAME[KINDS] = {"Temperature only", "Single", "Double", "Double by state", "Learned curve", "Combined", "Equilibrium"};
constexpr int KNOTS = 15, MOST = KNOTS;
constexpr float KNOT[KNOTS] = {0, 15, 30, 60, 120, 180, 300, 450, 600, 900, 1200, 1800, 2700, 3600, 5400};
constexpr float FORGET_S = 300;
constexpr float GONE_S = 4 * 3600;  // the curve ends in zero here
constexpr int CUTS = 7;  // the lines of Equilibrium: measuring stopped this long after power on
constexpr float CUT_S[CUTS] = {0, 300, 600, 900, 1800, 2700, 3600};  // (0 = right after the first C2 C4 C6)
inline int cutOf(double on) {  // the nearest
  int c = 0;
  while (c < CUTS - 1 && on > (CUT_S[c] + CUT_S[c + 1]) / 2) c++;
  return c;
}
struct Half {  // of the pitch, or of the octaves
  float perC = 0;            // on top of the correction that is used now
  float tau[2] = {240, 900};
  float a[MOST] = {};        // times x
};
struct Model {
  uint8_t kind = TEMPERATURE, spare[3] = {};
  float refC = 23.5f, heatS = 0, coolS = 0;
  float own = 0;             // octaves: what stays when it is warm
  Half pitch, scale;
  // Only for Equilibrium
  float rest = 0;                                  // C4 when it is warm, at refC
  float perScale[CUTS] = {}, doubt[CUTS] = {};     // ct that C4 still has to go per ct of the octaves, and how well that fitted
  uint16_t left[2][CUTS][KNOTS] = {};              // the part that is left (65535 = all), [0] pitch, [1] octaves
};
// A turned knob moves C4, but not the octaves. So the octaves say how far C4 should be, and the rest is the knob. Only when
// it is too much for chance: small differences are better left alone. Before ten minutes C4 and the octaves don't go together
// well (15 ct of difference in a real test where nobody touched anything), so there only a big turn counts
constexpr float KNOB_CT[CUTS] = {40, 40, 10, 6, 6, 6, 6}, KNOB_DOUBT = 3;
inline float knob(const Model &m, int cut, float awayPitch, float awayScale) {
  const float k = awayPitch - m.perScale[cut] * awayScale;
  return std::fabs(k) > std::max(KNOB_CT[cut], KNOB_DOUBT * m.doubt[cut]) ? k : 0;
}
inline float leftOver(const Model &m, bool scale, int cut, float u) {  // after the last knot it stays as it is
  const uint16_t *y = m.left[scale][cut];
  if (u <= 0) return y[0] / 65535.0f;
  for (int i = 0; i < KNOTS - 1; i++)
    if (u < KNOT[i + 1]) return (y[i] + ((float)y[i + 1] - y[i]) * (u - KNOT[i]) / (KNOT[i + 1] - KNOT[i])) / 65535.0f;
  return y[KNOTS - 1] / 65535.0f;
}
inline int terms(int kind) { return kind == TEMPERATURE || kind == EQUILIBRIUM ? 0 : kind == SINGLE ? 1 : kind == STATE ? 4 : kind == CURVE ? KNOTS : 2; }
// The shapes, at time t. out[] x a[] = the warm-up
inline void basis(int kind, const float tau[2], float x, float t, float *out) {
  if (!terms(kind)) return;
  if (kind == CURVE) {
    for (int i = 0; i < KNOTS; i++) out[i] = 0;
    if (t >= GONE_S) return;
    int i = 0;
    while (i < KNOTS - 1 && t >= KNOT[i + 1]) i++;
    const float next = i < KNOTS - 1 ? KNOT[i + 1] : GONE_S, part = (std::max(0.0f, t) - KNOT[i]) / (next - KNOT[i]);
    out[i] = x * (1 - part);
    if (i < KNOTS - 1) out[i + 1] = x * part;
    return;
  }
  out[0] = x * std::exp(-t / tau[0]);
  if (kind == SINGLE) return;
  out[1] = x * std::exp(-t / tau[1]);
  if (kind == STATE) out[2] = out[0] * x / 20, out[3] = out[1] * x / 20;  // (20: keeps the numbers about equally large)
}
inline float warmUp(const Model &m, const Half &h, float x, float t) {
  float b[MOST], sum = 0;
  basis(m.kind, h.tau, x, t, b);
  for (int i = 0; i < terms(m.kind); i++) sum += h.a[i] * b[i];
  return sum;
}

// ---------------------------------------------------------------- learning: least squares
constexpr int ROOM = MOST + 1;
struct Normal {  // the sums, and the answer
  float aa[ROOM][ROOM], ay[ROOM], yy;
  mutable double l[ROOM][ROOM];  // work space of solve(): 2 KB is too much for the stack of a task
  int n;
  void begin(int k) { memset((void *)this, 0, sizeof *this), n = k; }
  void add(const float *f, float y, float w) {
    for (int i = 0; i < n; i++) {
      const float v = w * f[i];
      if (v == 0) continue;
      ay[i] += v * y;
      for (int j = 0; j <= i; j++) aa[i][j] += v * f[j];
    }
    yy += w * y * y;
  }
  // `keep` = how hard number 0 is pulled to `prior`, and the others to 0 (only as much as the sums need to be solvable)
  bool solve(float prior, float keep, double *out, double &cost) const {
    double b[ROOM];
    for (int i = 0; i < n; i++) {
      b[i] = ay[i] + (i ? 0 : keep * prior);
      for (int j = 0; j <= i; j++) {
        double v = aa[i][j] + (i == j ? (i ? 1e-4 * aa[i][i] + 1e-7 : keep) : 0);
        for (int k = 0; k < j; k++) v -= l[i][k] * l[j][k];
        if (i == j) {
          if (v <= 0) return false;
          l[i][i] = std::sqrt(v);
        } else {
          l[i][j] = v / l[j][j];
        }
      }
      for (int j = 0; j < i; j++) b[i] -= l[i][j] * b[j];
      b[i] /= l[i][i];
    }
    for (int i = n - 1; i >= 0; i--) {
      for (int j = i + 1; j < n; j++) b[i] -= l[j][i] * b[j];
      out[i] = b[i] /= l[i][i];
    }
    cost = yy;
    for (int i = 0; i < n; i++) {
      cost -= 2 * out[i] * ay[i];
      for (int j = 0; j <= i; j++) cost += (i == j ? 1 : 2) * out[i] * out[j] * aa[i][j];
    }
    cost = std::max(0.0, cost);
    return true;
  }
};
constexpr float SMOOTH = 0.5f;
constexpr int TAUS = 8;
constexpr float TAU[TAUS] = {60, 120, 240, 400, 600, 900, 1500, 2700};
constexpr float LAG[4] = {0, 120, 300, 600};

// Learns one oscillator from some tracks. use = a bit per track. rest() = let others work; true = stop
template <typename R>
class Fitter {
 public:
  Model trial;  // room for costs(): a model is too large for the stack of a task
  Fitter(const Track *const *t, int n, R rest) : t_(t), n_(n), rest_(rest) {}
  // Ct per degree of the room, from the tests where it was warm already (A/B). NAN = there are none, or the temperature stood still.
  // This matters a lot: during a warm-up the sensor gets warmer too, so a warm-up alone can't tell the two apart. With
  // Jokke's five real tests of 1 January, knowing this made the prediction after ten minutes twice as good
  float perDegree(int o) {
    uint32_t calm = 0;
    for (int i = 0; i < n_; i++) calm |= (uint32_t)!t_[i]->warm << i;
    o_ = o, use_ = calm, sure_ = false;
    Model &m = work_;
    m = Model();
    if (!calm || !half(m, false, 0)) return NAN;
    return sums_.aa[0][0] > 0.05f && std::fabs(m.pitch.perC) < 100 ? m.pitch.perC : NAN;  // (at least 0.2 degrees of movement)
  }
  // priorPitch = what perDegree() said, or a thermal profile. NAN = not known: then the warm-ups must teach it, not very well
  bool fit(Model &m, int kind, int o, uint32_t use, float refC, float priorPitch) {
    sure_ = std::isfinite(priorPitch);
    if (!sure_) priorPitch = 0;
    o_ = o, use_ = use;
    if (kind == EQUILIBRIUM) return sure_ && equilibrium(m, refC, priorPitch);  // (it can't learn ct per degree itself)
    m = Model(), m.kind = kind == COMBINED ? (uint8_t)DOUBLE : (uint8_t)kind, m.refC = refC;
    own(m);
    if (kind == TEMPERATURE || kind == CURVE) {
      if (!half(m, false, priorPitch) || !half(m, true, 0)) return false;
    } else {
      if (!search(m, false, priorPitch) || !search(m, true, 0)) return false;
    }
    if (kind == COMBINED) {
      m.kind = COMBINED;
      Model &best = best_, &q = work_;  // (not on the stack)
      best = m;
      double least = 1e30;
      for (float h : LAG)
        for (float c : LAG) {
          q = m;
          q.heatS = h, q.coolS = c;
          if (rest_()) return false;
          double a, b;
          if (!half(q, false, priorPitch, &a) || !half(q, true, 0, &b)) continue;
          if (a + models::NOTES_SQ * b < least * 0.999) least = a + models::NOTES_SQ * b, best = q;
        }
      m = best;
    }
    for (const Half *h : {&m.pitch, &m.scale})
      for (float v : h->a)
        if (!std::isfinite(v)) return false;
    return !rest_();
  }

 private:
  // The value of a track at some moment: a line between two measurements. After the last one it stays
  float valueAt(const Track &t, bool scale, double on, float perC, float refC) const {
    double beforeOn = NAN, before = NAN;
    for (int q = 0; q < t.n[o_]; q++) {
      const Point &p = t.p[o_][q];
      if (p.scale != scale || p.scale != p.pure) continue;
      const double v = scale ? p.v : p.v - perC * (p.c - refC);
      if (p.on >= on) return (float)(std::isnan(before) || p.on <= beforeOn ? v : before + (v - before) * (on - beforeOn) / (p.on - beforeOn));
      beforeOn = p.on, before = v;
    }
    return (float)before;
  }
  // Where a track stood when the measuring stopped. False = it had not measured enough by then
  struct Stood {
    float ct = NAN, scale = NAN;
    double onPitch = 0, onScale = 0;
  };
  bool stoodAt(const Track &t, int cut, float perC, float refC, Stood &s) const {
    for (int q = 0; q < t.n[o_]; q++) {
      const Point &p = t.p[o_][q];
      if (std::isfinite(s.ct) && std::isfinite(s.scale) && p.on > CUT_S[cut]) break;
      if (p.scale != p.pure) continue;
      if (p.scale) s.scale = p.v, s.onScale = p.on;
      else s.ct = p.v - perC * (p.c - refC), s.onPitch = p.on;
    }
    return std::isfinite(s.ct) && std::isfinite(s.scale);
  }
  bool equilibrium(Model &m, float refC, float perC) {
    m = Model(), m.kind = EQUILIBRIUM, m.refC = refC, m.pitch.perC = perC;
    // Where they end: the last ten C4s and the last five octave errors. Every test counts for the same
    double sum[2] = {};
    int tests = 0;
    for (int i = 0; i < n_; i++) {
      if (!has(i) || !t_[i]->warm) continue;
      const Track &t = *t_[i];
      double end[2] = {};
      int n[2] = {};
      for (int q = t.n[o_] - 1; q >= 0; q--) {
        const Point &p = t.p[o_][q];
        if (p.scale != p.pure) continue;
        if (n[p.scale] < (p.scale ? 5 : 10)) end[p.scale] += p.scale ? p.v : p.v - perC * (p.c - refC), n[p.scale]++;
      }
      if (!n[0] || !n[1]) continue;
      for (int k = 0; k < 2; k++) sum[k] += end[k] / n[k];
      tests++;
    }
    if (tests < 2) return false;
    m.rest = (float)(sum[0] / tests), m.own = (float)(sum[1] / tests);
    for (int c = 0; c < CUTS; c++) {
      double aa[2] = {}, ad[2][KNOTS] = {}, sp = 0, pp = 0;
      int n = 0;
      for (int i = 0; i < n_; i++) {
        Stood s;
        if (!has(i) || !t_[i]->warm || !stoodAt(*t_[i], c, perC, refC, s)) continue;
        if (rest_()) return false;
        const double away[2] = {s.ct - m.rest, s.scale - m.own}, from[2] = {s.onPitch, s.onScale};
        for (int k = 0; k < 2; k++) {
          aa[k] += away[k] * away[k];
          for (int j = 0; j < KNOTS; j++) ad[k][j] += away[k] * (valueAt(*t_[i], k, from[k] + KNOT[j], perC, refC) - (k ? m.own : m.rest));
        }
        sp += away[1] * away[0], pp += away[0] * away[0], n++;
      }
      if (n < 2) return false;
      for (int k = 0; k < 2; k++)
        for (int j = 0; j < KNOTS; j++) m.left[k][c][j] = (uint16_t)std::lround(65535 * std::min(1.0, std::max(0.0, aa[k] > 0 ? ad[k][j] / aa[k] : 1.0)));
      m.perScale[c] = aa[1] > 0 ? (float)(sp / aa[1]) : 0;
      m.doubt[c] = (float)std::sqrt(std::max(0.0, pp - m.perScale[c] * sp) / (n - 1));
    }
    return std::isfinite(m.rest) && std::isfinite(m.own);
  }
  bool has(int i) const { return (use_ >> i & 1) && t_[i]->n[o_] > 3; }
  // What the octaves do when it is warm: the average after an hour, or long after the power on
  void own(Model &m) {
    double sum = 0, n = 0;
    for (int i = 0; i < n_; i++)
      if (has(i))
        for (int k = 0; k < t_[i]->n[o_]; k++) {
          const Point &p = t_[i]->p[o_][k];
          if (p.scale && (!t_[i]->warm || p.on > 3600)) sum += p.v, n++;
        }
    m.own = n >= 5 ? (float)(sum / n) : 0;
  }
  bool search(Model &m, bool scale, float prior) {
    Half &h = scale ? m.scale : m.pitch, best = h;
    double least = 1e30, cost;
    for (int i = 0; i < TAUS; i++)
      for (int j = m.kind == SINGLE ? i : i + 2; j < (m.kind == SINGLE ? i + 1 : TAUS); j++) {  // (two times that are almost equal: no solution)
        if (rest_()) return false;
        h.tau[0] = TAU[i], h.tau[1] = TAU[j];
        if (half(m, scale, prior, &cost) && cost < least * 0.999) least = cost, best = h;
      }
    h = best;
    return least < 1e29;
  }
  bool half(Model &m, bool scale, float prior, double *cost = nullptr) {
    Half &h = scale ? m.scale : m.pitch;
    const int k = terms(m.kind), all = k + 1;
    Normal &s = sums_;
    s.begin(all);
    double weight = 0;
    for (int i = 0; i < n_; i++) {
      if (!has(i)) continue;
      const Track &t = *t_[i];
      if (t.warm && k && std::isnan(t.x[o_])) continue;
      const float x = t.warm ? t.x[o_] - m.own : 0;
      // Every test has its own tuning: that is taken off the pitch. And every test counts for the same, long or short
      float mean[ROOM] = {}, my = 0, f[ROOM];
      int n = 0;
      for (int pass = scale ? 1 : 0; pass < 2; pass++) {
        models::Effective &eff = eff_;
        eff.begin(m.heatS, m.coolS);
        if (pass && !scale) {
          if (n < 3) break;
          for (int j = 0; j < all; j++) mean[j] /= n;
          my /= n;
        }
        if (scale)
          for (int q = 0; q < t.n[o_]; q++) n += t.p[o_][q].scale;
        for (int q = 0; q < t.n[o_] && (n || !pass); q++) {
          const Point &p = t.p[o_][q];
          eff.add(p.on, p.c);
          if (p.scale != scale) continue;
          f[0] = eff.now() - m.refC;
          basis(m.kind, h.tau, x, t.warm ? p.on : GONE_S, f + 1);
          const float y = scale ? p.v - m.own : p.v;
          if (!pass) {
            for (int j = 0; j < all; j++) mean[j] += f[j];
            my += y, n++;
            continue;
          }
          for (int j = 0; j < all; j++) f[j] -= mean[j];
          s.add(f, y - my, 1.0f / n);
        }
      }
      if (rest_()) return false;
      weight += n > 0;
    }
    if (!weight) return false;
    if (m.kind == CURVE)  // where there are no measurements the line goes straight on, and does not fall to zero
      for (int i = 0; i + 2 < KNOTS; i++) {
        const float a = KNOT[i + 1] - KNOT[i], b = KNOT[i + 2] - KNOT[i + 1], all = (a + b) / 2;
        float f[ROOM] = {};
        f[i + 1] = -all / a, f[i + 2] = all / a + all / b, f[i + 3] = -all / b;
        s.add(f, 0, (float)(SMOOTH * weight));
      }
    double out[ROOM], c;
    if (!s.solve(prior, (float)((sure_ ? 2 : 0.02) * weight), out, c)) return false;
    h.perC = (float)out[0];
    for (int j = 0; j < k; j++) h.a[j] = (float)out[j + 1];
    if (cost) *cost = c / weight;
    return true;
  }
  const Track *const *t_;
  int n_, o_ = 0;
  uint32_t use_ = 0;
  bool sure_ = false;
  R rest_;
  Normal sums_;
  models::Effective eff_;  // (4 KB: not on the stack of a task)
  Model work_, best_;
};

// ---------------------------------------------------------------- predicting
// Gets what was measured, in the order in which it happened, and says how it goes on. It never knows more than that
class Predictor {
 public:
  void begin(const Model *m, bool warm) {
    m_ = m, warm_ = warm && m->kind != TEMPERATURE;
    eff_.begin(m->heatS, m->coolS);
    x_ = NAN, sw_ = sww_ = 0, n_ = scaleOn_ = pitchOn_ = 0, pw_ = pp_ = pww_ = ppw_ = 0;
  }
  void temp(double on, float c) { eff_.add(on, c); }
  float effC() const { return eff_.now(); }
  float x() const { return x_; }
  // A measured octave error / C4 error. Together they also say whether this warm-up is a bit stronger or weaker
  void scale(double on, float ct) {
    if (!warm_ || !std::isfinite(ct)) return;
    const float e = ct - m_->own - env(m_->scale);
    if (std::isnan(x_)) x_ = first(on, e);
    const float w = warmUp(*m_, m_->scale, x_, (float)on);
    const double f = fade(on, scaleOn_);
    sw_ = sw_ * f + w * e, sww_ = sww_ * f + w * w;
  }
  void pitch(double on, float ct) {
    if (!warm_ || !std::isfinite(ct) || std::isnan(x_)) return;
    const double w = warmUp(*m_, m_->pitch, x_, (float)on), p = ct - env(m_->pitch);
    const double f = fade(on, pitchOn_);
    n_ = n_ * f + 1, pw_ = pw_ * f + w, pp_ = pp_ * f + p, pww_ = pww_ * f + w * w, ppw_ = ppw_ * f + p * w;
  }
  // At this moment. Only the difference between two moments means something
  float envPitch() const { return env(m_->pitch); }
  float envScale() const { return env(m_->scale); }
  float warmPitch(double on) const { return warm_ && std::isfinite(x_) ? warmUp(*m_, m_->pitch, x_, (float)on) : 0; }
  float warmScale(double on) const { return warm_ && std::isfinite(x_) ? warmUp(*m_, m_->scale, x_, (float)on) : 0; }
  // Equilibrium: how far are they from the end, if this is what was measured? NAN for the others, and when it is warm already
  float away(bool scale, float ct, float envThen) const {
    return warm_ && m_->kind == EQUILIBRIUM ? ct - envThen - (scale ? m_->own : m_->rest) : NAN;
  }
  const Model &model() const { return *m_; }
  struct Gain {  // frozen together with the last measurement
    float pitch = 1, scale = 1;
  };
  Gain gain() const {
    Gain g;
    if (!warm_ || std::isnan(x_)) return g;
    // (1 until the measurements say otherwise: as sure as if the octaves were 0.5 ct and the pitch 5 ct off)
    g.scale = clamp((float)((sw_ + 0.25) / (sww_ + 0.25)));
    if (n_ > 1) g.pitch = clamp((float)((ppw_ - pp_ * pw_ / n_ + 25) / (pww_ - pw_ * pw_ / n_ + 25)));
    return g;
  }

 private:
  // What was measured five minutes ago counts much less: it is about how fast it goes now
  static double fade(double on, double &last) {
    const double f = std::exp(-std::max(0.0, on - last) / FORGET_S);
    last = on;
    return f;
  }
  static float clamp(float g) { return std::min(1.5f, std::max(0.5f, std::isfinite(g) ? g : 1)); }
  float env(const Half &h) const { return std::isfinite(eff_.now()) ? h.perC * (eff_.now() - m_->refC) : 0; }
  // x belongs to the first minute. Did the measuring begin later? Then: which x would give this much by now?
  float first(double on, float e) const {
    if (on < 150 || m_->kind == EQUILIBRIUM) return e;
    float lo = -60, hi = 60;
    for (int i = 0; i < 24; i++) {
      const float mid = (lo + hi) / 2;
      (warmUp(*m_, m_->scale, mid, (float)on) < e ? lo : hi) = mid;
    }
    return std::fabs(lo) < 59 ? (lo + hi) / 2 : 0;  // (no such x: it is warm already)
  }
  const Model *m_ = nullptr;
  bool warm_ = false;
  models::Effective eff_;
  float x_ = NAN;
  double sw_ = 0, sww_ = 0, pw_ = 0, pp_ = 0, pww_ = 0, ppw_ = 0;
  double n_ = 0, scaleOn_ = 0, pitchOn_ = 0;
};

// ---------------------------------------------------------------- the check: measuring stops, and then?
// The correction that exists now, as a model: the thermal profile, without its warm-up. (The table's part is in CURRENT already)
inline Model nowOf(const models::Profile &p, bool own, const thermal::Table &t) {
  Model m;
  m.refC = p.refTempC;
  if (own) m.heatS = p.heatS, m.coolS = p.coolS, m.pitch.perC = p.pitchCt, m.scale.perC = p.scaleCt - t.scale;
  return m;
}
constexpr int STOPS = 8;
constexpr int STOP_MIN[STOPS] = {0, 5, 10, 15, 30, 45, 60, -1};  // -1 = never
constexpr const char *STOP_NAME[STOPS] = {"First C2 C4 C6", "5 min", "10 min", "15 min", "30 min", "45 min", "60 min", "Never"};
enum Way { NOW, PREDICTED, MEASURED, CHECKS };  // the correction of now with a frozen start, the prediction, and adaptive.h as it was really measured
constexpr const char *WAY_NAME[CHECKS] = {"Current", "Predicted", "Adaptive, measured"};
struct Errors {
  double e[STOPS][CHECKS];
  bool after[STOPS];  // this note comes after the last measurement: it counts
};
// The last measurements that were allowed, and what the model said at that moment. Only what CHANGED since then is added,
// so whatever was wrong then (tuning, temperature, warm-up) is in `ct` and `scale` already, and never counts twice
struct Anchor {
  float ct = NAN, envPitch = 0, scale = NAN, envScale = 0;
  double onPitch = 0, onScale = 0;
  Predictor::Gain gain;
  float pitchAt(const Predictor &p, double on) const { return back(p, false, on) + ct + p.envPitch() - envPitch + gain.pitch * (p.warmPitch(on) - p.warmPitch(onPitch)); }
  float scaleAt(const Predictor &p, double on) const { return back(p, true, on) + scale + p.envScale() - envScale + gain.scale * (p.warmScale(on) - p.warmScale(onScale)); }
  // Equilibrium: how much of the distance is gone by now
  float back(const Predictor &p, bool octaves, double on) const {
    const float far = p.away(true, scale, envScale);
    if (!std::isfinite(far)) return 0;
    const int cut = cutOf(onPitch);
    if (octaves) return far * (leftOver(p.model(), true, cut, (float)(on - onScale)) - 1);
    float c4 = p.away(false, ct, envPitch);
    if (!std::isfinite(c4)) return 0;
    c4 -= knob(p.model(), cut, c4, far);
    return c4 * (leftOver(p.model(), false, cut, (float)(on - onPitch)) - 1);
  }
};

// ---------------------------------------------------------------- which kind? Chosen with the tests it learns from, never with the one for the check
// How far off a model is on a track: RMS in ct over the 88 keys, when measuring stops at once, after five and after ten minutes
// (v3.72 five too: the exponential kinds are good at 0 and 10 and very bad in between)
template <typename R>
float costOf(const Model &m, const Track &t, int o, Predictor &p, R rest) {
  double sq = 0;
  int parts = 0;
  for (const float stop : {0.0f, 300.0f, 600.0f}) {
    p.begin(&m, t.warm);
    Anchor a;
    double e[2] = {};
    int n[2] = {};
    for (int i = 0; i < t.n[o] && !rest(); i++) {
      const Point &q = t.p[o][i];
      p.temp(q.on, q.c);
      const bool have = std::isfinite(q.scale ? a.scale : a.ct);
      if (have && q.on > stop) {
        const double d = (q.scale ? a.scaleAt(p, q.on) : a.pitchAt(p, q.on)) - q.v;
        e[q.scale] += d * d, n[q.scale]++;
        continue;
      }
      if (q.scale != q.pure) continue;  // (a test only uses C2 and C6 for this)
      if (q.scale) p.scale(q.on, q.v), a.scale = q.v, a.onScale = q.on, a.envScale = p.envScale();
      else p.pitch(q.on, q.v), a.ct = q.v, a.onPitch = q.on, a.envPitch = p.envPitch();
      a.gain = p.gain();
    }
    if (n[0] && n[1]) sq += e[0] / n[0] + models::NOTES_SQ * e[1] / n[1], parts++;
  }
  return parts ? (float)std::sqrt(sq / parts) : NAN;
}
// The simplest one that is (almost) as good as the best
inline int simplest(const float cost[KINDS]) {
  float best = 1e9f;
  for (int k = 0; k < KINDS; k++)
    if (std::isfinite(cost[k])) best = std::min(best, cost[k]);
  for (int k = 0; k < KINDS; k++)
    if (std::isfinite(cost[k]) && cost[k] <= best * 1.15f + 0.1f) return k;
  return DOUBLE;  // too few tests to compare: a part that warms up fast and one that does it slowly
}
// cost[h][k] = kind k when test h is the one for the check. For that, every other test is once left out of the learning.
// (Leaving out h and j is the same learning for both of them, so it is done once per pair)
template <typename R>
bool costs(Fitter<R> &fit, const Track *const *t, int n, int o, float refC, float prior, float cost[SESSIONS + 1][KINDS], Predictor &p, R rest) {
  float sum[SESSIONS + 1][KINDS] = {};
  int got[SESSIONS + 1][KINDS] = {};
  for (int h = 0; h <= n; h++)  // h = n: nothing is kept apart, for the final choice
    for (int j = 0; j < h; j++)
      for (int k = 0; k < KINDS; k++) {
        const uint32_t use = ((1u << n) - 1) & ~(1u << h) & ~(1u << j);
        Model &m = fit.trial;
        if (rest()) return false;
        if (!fit.fit(m, k, o, use, refC, prior)) continue;
        auto one = [&](int held, int on) {
          if (!t[on]->warm) return;
          const float c = costOf(m, *t[on], o, p, rest);
          if (std::isfinite(c)) sum[held][k] += c * c, got[held][k]++;
        };
        one(h, j);
        if (h < n) one(j, h);
      }
  for (int h = 0; h <= n; h++)
    for (int k = 0; k < KINDS; k++) cost[h][k] = got[h][k] ? std::sqrt(sum[h][k] / got[h][k]) : NAN;
  return !rest();
}

class Replay {  // one oscillator of one three-point test, note by note
 public:
  // base = the temperature model for NOW (only the environment), nullptr: the pitch does not follow the temperature
  void begin(const adaptive::Head *h, int o, const Model *m, const Model *base, bool warm) {
    h_ = h, o_ = o;
    static const Model none;
    p_[0].begin(base ? base : &none, false), p_[1].begin(m, warm);
    for (auto &a : a_)
      for (Anchor &b : a) b = Anchor();
    last_ = 0;
  }
  float x() const { return p_[1].x(); }
  bool over() const { return last_ < 0; }  // the power was off in the middle: it stopped there
  template <typename F>
  void sweep(const adaptive::Sweep &w, F fn) {
    if (last_ >= 0) last_ = w.sinceOnMs / 1000.0 < last_ - 60 ? -1 : w.sinceOnMs / 1000.0;
    if (over()) return;
    for (int i = 0; i < w.n; i++) {
      const adaptive::Place &p = w.place[i];
      if (!adaptive::done(p)) continue;
      const bool noRaw = p.flags & adaptive::flag::NO_RAW;
      const int way = noRaw ? adaptive::CURRENT : adaptive::RAW;
      const double on = (w.sinceOnMs + p.p[way][o_].atMs) / 1000.0, at = on - adaptive::originS(*h_);
      if (p.rawC100 != INT16_MIN)
        for (Predictor &q : p_) q.temp(on, p.rawC100 / 100.0f);
      const double got = adaptive::errorOf(p, way, o_);
      if (adaptive::Table::counts(p) && adaptive::Table::matched(p, o_) && std::isfinite(got)) {
        Errors x;
        const double was = noRaw ? adaptive::currentOf(h_->base.setup, p, o_).volts() : 0;
        for (int s = 0; s < STOPS; s++) {
          x.after[s] = STOP_MIN[s] < 0 || at > STOP_MIN[s] * 60;
          for (int k = 0; k < 2; k++) {
            const Anchor &a = a_[k][s];
            x.e[s][k] = NAN;
            if (std::isnan(a.ct) || std::isnan(a.scale)) continue;
            x.e[s][k] = left(p, got, was, a.pitchAt(p_[k], on), a.scaleAt(p_[k], on));
          }
          x.e[s][MEASURED] = h_->cfg.predict ? NAN : adaptive::errorOf(p, adaptive::ADAPTIVE, o_);  // (that test played a prediction)
        }
        fn(i, p, x);
      }
      // Only now: this note may be used for the next ones. At the end (88 keys) C4 is still measured, but nobody may look
      if (w.last) continue;
      if (p.key == REF && adaptive::usable(p.p[adaptive::RAW][o_])) take(false, (float)adaptive::errorOf(p, adaptive::RAW, o_), on, at);
      if (i == 3) take(true, std::isfinite(w.bracket[o_].ct) ? w.bracket[o_].ct : w.plain[o_].ct, w.plain[o_].onMs ? w.plain[o_].onMs / 1000.0 : on, at);
    }
  }

 private:
  void take(bool scale, float ct, double on, double at) {
    if (!std::isfinite(ct)) return;
    for (int k = 0; k < 2; k++) {
      bool told = false;
      for (int s = STOPS - 1; s >= 0; s--) {  // the one that goes on for longest first: it hears everything
        Anchor &a = a_[k][s];
        float &v = scale ? a.scale : a.ct;
        if (std::isfinite(v) && STOP_MIN[s] >= 0 && at > STOP_MIN[s] * 60) continue;
        if (!told) scale ? p_[k].scale(on, ct) : p_[k].pitch(on, ct), told = true;
        v = ct, a.gain = p_[k].gain();
        if (scale) a.onScale = on, a.envScale = p_[k].envScale();
        else a.onPitch = on, a.envPitch = p_[k].envPitch();
      }
    }
  }
  double left(const adaptive::Place &p, double got, double was, float refCt, float scaleCt) const {
    adaptive::Place q = p;
    q.refCt[o_] = refCt, q.scale[o_].ct = scaleCt;
    bool clipped = false;
    return models::leftWith(h_->base.setup, o_, p.key, p.usedC, got, was,
                            adaptive::currentOf(h_->base.setup, q, o_).volts() + adaptive::extraCt(q, o_) / 1200, clipped);
  }
  const adaptive::Head *h_ = nullptr;
  int o_ = 0;
  Predictor p_[2];
  Anchor a_[2][STOPS];
  double last_ = 0;
};

// ---------------------------------------------------------------- good enough to play with? The goals of the request
struct Goal {
  bool rms, p95, within;
  bool all() const { return rms && p95 && within; }
};
inline Goal goal(float rms, float p95, float within5) { return {rms <= 2, p95 <= 5, within5 >= 99}; }

constexpr int CSV_LINE = 420;
inline std::string csvHead() {
  std::string h = "session,oscillator,sweep,midi,all_keys_at_end,since_power_on_s,temp_c,model,first_scale_ct_oct,raw_error_ct,current_measured_ct,adaptive_measured_ct";
  for (const char *way : {"current", "predicted"})
    for (int m : STOP_MIN) h += std::string(",") + way + (m < 0 ? "_always" : "_stop_" + std::to_string(m) + "min") + "_ct";
  return h + "\n";
}
// Errors before the measuring stops are in it too: they don't count, but then the lines are complete
inline int csvLine(char *out, int size, uint32_t session, const adaptive::Sweep &w, int i, int o, const Errors &x, const char *model, float first) {
  const adaptive::Place &p = w.place[i];
  octdrift::Line l{out, out + size};
  l.put("%lu,%d,%lu,%d,%d", (unsigned long)session, o + 1, (unsigned long)w.id, p.key, w.last);
  l.num((w.sinceOnMs + p.p[adaptive::CURRENT][o].atMs) / 1000.0, 2), l.num(p.rawC100 == INT16_MIN ? NAN : p.rawC100 / 100.0, 2);
  l.put(",%s", model);
  l.num(first, 2);
  for (int k = 0; k < adaptive::WAYS; k++) l.num(adaptive::errorOf(p, k, o), 3);
  for (int k : {NOW, PREDICTED})
    for (int s = 0; s < STOPS; s++) l.num(x.e[s][k], 2);
  l.put("%s", "\n");
  return (int)(l.at - out);
}
}  // namespace predict
