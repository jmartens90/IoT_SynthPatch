// The UTC day of a unix time as one number: 1797938052 -> 20261222. The log files are named after it.
//
// Not with gmtime(): time_t has only 32 bits with a sign on this chip. "CSV all" asks for everything
// up to 0xFFFFFFFF, which gmtime() took for the last second of 1969, so every day file was "too new"
// and only the last minute, still in RAM, came out (fixed in v3.37.2).
#pragma once
#include <cstdint>

inline uint32_t logDayOf(uint32_t t) {
  // Count from 1 March of the year 0: then the leap day is the last day of a year, and the lengths
  // of the months follow one simple formula. (719468 = days from there to 1 January 1970.)
  const uint32_t days = t / 86400 + 719468;
  const uint32_t era = days / 146097, inEra = days % 146097;  // 400 years are always 146097 days
  const uint32_t year = (inEra - inEra / 1460 + inEra / 36524 - inEra / 146096) / 365;
  const uint32_t inYear = inEra - (365 * year + year / 4 - year / 100);
  const uint32_t m = (5 * inYear + 2) / 153;  // 0 = March ... 11 = February
  const uint32_t day = inYear - (153 * m + 2) / 5 + 1, month = m < 10 ? m + 3 : m - 9;
  return (era * 400 + year + (month <= 2 ? 1 : 0)) * 10000 + month * 100 + day;
}
