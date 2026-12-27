// pe-parse needs peparse::from_utf16; upstream pulls ICU for it. Resource
// names here are plain UTF-16LE, so a small converter is enough.
#include <pe-parse/to_string.h>
#include <cstdint>
#include <string>
namespace peparse {
std::string from_utf16(const UCharString &u) {
  std::string out;
  for (size_t i = 0; i < u.size(); ++i) {
    uint32_t cp = static_cast<uint16_t>(u[i]);
    if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < u.size()) {
      uint32_t lo = static_cast<uint16_t>(u[i + 1]);
      if (lo >= 0xDC00 && lo <= 0xDFFF) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); ++i; }
    }
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    else { out += static_cast<char>(0xF0 | (cp >> 18)); out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
  }
  return out;
}
} // namespace peparse
