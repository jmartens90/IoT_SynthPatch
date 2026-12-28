// mdns.h - "who is synthpatch.local?" The question that finds the module on your own network without a server:
// it goes to everybody at once (224.0.0.251), and only the module that has this name answers with its address.
// Android can't look up such names in every version, so we ask it ourselves. Plain C++, no Qt:
// tests/test_answers.cpp checks it. The packets are ordinary DNS packets (RFC 1035 and 6762).
#pragma once
#include <cstdint>
#include <string>

namespace mdns {

inline std::string question(const std::string &host) {  // "synthpatch", without .local
  std::string p("\0\0\0\0\0\1\0\0\0\0\0\0", 12);  // one question, nothing else
  p += char(host.size()) + host + '\5' + "local" + '\0';
  p += std::string("\0\1\x80\1", 4);  // type A = an IPv4 address; 0x8000 = answer only to me
  return p;
}

// Goes past a name in the packet: words with their length in front, or a pointer to an earlier name.
// Puts the words in `name`. false = a broken packet
inline bool readName(const uint8_t *d, size_t n, size_t &at, std::string &name) {
  size_t i = at;
  bool jumped = false;
  name.clear();
  for (int guard = 0; guard < 32; guard++) {
    if (i >= n) return false;
    const uint8_t len = d[i];
    if (len >= 0xC0) {
      if (i + 1 >= n) return false;
      if (!jumped) at = i + 2;
      jumped = true;
      i = size_t(len & 0x3F) << 8 | d[i + 1];
      continue;
    }
    if (len == 0) {
      if (!jumped) at = i + 1;
      return true;
    }
    if (len > 63 || i + 1 + len > n) return false;
    if (!name.empty()) name += '.';
    for (size_t k = 0; k < len; k++) {
      const char c = char(d[i + 1 + k]);
      name += c >= 'A' && c <= 'Z' ? char(c + 32) : c;
    }
    i += 1 + size_t(len);
  }
  return false;
}

// "192.168.1.20" when this packet is the answer for `host`, "" for all the other talk on the network
inline std::string address(const char *data, size_t n, const std::string &host) {
  const uint8_t *d = reinterpret_cast<const uint8_t *>(data);
  if (n < 12 || !(d[2] & 0x80)) return "";  // too short, or a question
  auto two = [&](size_t i) { return d[i] << 8 | d[i + 1]; };
  const int questions = two(4), records = two(6) + two(8) + two(10);
  size_t at = 12;
  std::string name;
  for (int i = 0; i < questions; i++) {
    if (!readName(d, n, at, name)) return "";
    at += 4;
  }
  for (int i = 0; i < records; i++) {
    if (!readName(d, n, at, name) || at + 10 > n) return "";
    const int type = two(at), size = two(at + 8);
    at += 10;
    if (at + size_t(size) > n) return "";
    if (type == 1 && size == 4 && name == host + ".local")
      return std::to_string(d[at]) + '.' + std::to_string(d[at + 1]) + '.' + std::to_string(d[at + 2]) + '.' + std::to_string(d[at + 3]);
    at += size_t(size);
  }
  return "";
}

}  // namespace mdns
