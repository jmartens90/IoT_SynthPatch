// logpart.h - the log for the phone app (v3.56): GET /api/log?from=<unix time>
//
// The log has a record every 15 s. The app wants to keep all of it, also over Bluetooth, so it gets one
// line per minute: the average of the 4 records. At most 6 hours per answer; the last line says where
// the next question starts, and "more" when there is more to get:
//
//   1798490400,2245,4410,26162.55,-120,13081.28,85
//   more,1798533600         or: end,1798533600
//
//   time, temperature x100, humidity x100, then per oscillator: frequency x100, drift in 1/100 cent
//
// An empty field = no value: no sensor, no sound, or notes were played (that is no drift). Drift is the
// error without our own correction, so what the oscillator would do by itself.
// No Arduino in here: tools/test_logpart.cpp tries it on a PC.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

namespace logpart {

constexpr uint32_t MINUTE = 60;
constexpr uint32_t SPAN = 6 * 3600;

// Which piece of the log is the answer. Only whole minutes, or the next question would get half of one again
struct Range {
  uint32_t from, to;  // from <= t < to
  bool more;
};
inline Range range(uint32_t from, uint32_t oldest, uint32_t now) {
  if (from < oldest) from = oldest;
  from -= from % MINUTE;
  now -= now % MINUTE;
  if (!oldest || from >= now) return {now, now, false};
  const bool more = now - from > SPAN;
  return {from, more ? from + SPAN : now, more};
}

// Give it the records in order, it gives a line when a minute is complete. Record = datalog::Record.
class Minutes {
 public:
  template <class Record>
  void add(const Record &r, uint8_t noDrift, std::string &out) {
    // a record is the average of the 15 s BEFORE its time
    const uint32_t minute = (r.t - 1) / MINUTE * MINUTE;
    if (minute != minute_) finish(out);
    minute_ = minute;
    if (r.tempC100 != INT16_MIN) nT_++, temp_ += r.tempC100, rh_ += r.rhC100;
    for (int c = 0; c < 2; c++) {
      const auto &k = r.ch[c];
      if (!(k.hz > 0) || (k.flags & noDrift)) continue;
      n_[c]++;
      hz_[c] += k.hz;
      drift_[c] += k.errC100 - k.corr10k * 12.0;  // 1/10000 V = 0.12 cent = 12/100
    }
    any_ = true;
  }
  void finish(std::string &out) {
    if (any_) {
      char b[96];
      int n = snprintf(b, sizeof b, "%u", (unsigned)minute_);
      n += nT_ ? snprintf(b + n, sizeof b - n, ",%.0f,%.0f", temp_ / nT_, rh_ / nT_) : snprintf(b + n, sizeof b - n, ",,");
      for (int c = 0; c < 2; c++)
        n += n_[c] ? snprintf(b + n, sizeof b - n, ",%.2f,%.0f", hz_[c] / n_[c] * 100, drift_[c] / n_[c]) : snprintf(b + n, sizeof b - n, ",,");
      out.append(b, n);
      out += '\n';
    }
    *this = Minutes();
  }

 private:
  uint32_t minute_ = 0;
  bool any_ = false;
  int nT_ = 0, n_[2] = {0, 0};
  double temp_ = 0, rh_ = 0, hz_[2] = {0, 0}, drift_[2] = {0, 0};
};

inline std::string lastLine(const Range &r) { return std::string(r.more ? "more," : "end,") + std::to_string(r.to) + "\n"; }

}  // namespace logpart
