#include "ImmutablePassportCore/U256.h"

#include <algorithm>

namespace imtbl::passport {

U256 U256::FromU64(std::uint64_t v) {
  U256 r;
  for (int i = 31; i >= 24; --i) {
    r.be[i] = static_cast<std::uint8_t>(v & 0xff);
    v >>= 8;
  }
  return r;
}

bool U256::FromDecimal(const std::string& s, U256* out) {
  if (s.empty()) return false;
  U256 r;
  for (const char c : s) {
    if (c < '0' || c > '9') return false;
    // r = r * 10 + digit, carrying through all 32 bytes; a carry out of the top byte is overflow.
    unsigned carry = static_cast<unsigned>(c - '0');
    for (int i = 31; i >= 0; --i) {
      const unsigned v = r.be[i] * 10u + carry;
      r.be[i] = static_cast<std::uint8_t>(v & 0xff);
      carry = v >> 8;
    }
    if (carry != 0) return false;
  }
  *out = r;
  return true;
}

bool U256::FromHex(const std::string& in, U256* out) {
  std::size_t p = 0;
  if (in.size() >= 2 && in[0] == '0' && (in[1] == 'x' || in[1] == 'X')) p = 2;
  const std::size_t n = in.size() - p;
  if (n == 0 || n > 64) return false;
  U256 r;
  // Fill from the right, two digits per byte.
  int byte = 31;
  for (std::size_t i = in.size(); i > p; byte--) {
    int lo, hi = 0;
    auto val = [](char c) -> int {
      if (c >= '0' && c <= '9') return c - '0';
      if (c >= 'a' && c <= 'f') return c - 'a' + 10;
      if (c >= 'A' && c <= 'F') return c - 'A' + 10;
      return -1;
    };
    lo = val(in[--i]);
    if (lo < 0) return false;
    if (i > p) {
      hi = val(in[--i]);
      if (hi < 0) return false;
    }
    r.be[byte] = static_cast<std::uint8_t>(hi * 16 + lo);
  }
  *out = r;
  return true;
}

bool U256::IsZero() const {
  return std::all_of(be.begin(), be.end(), [](std::uint8_t b) { return b == 0; });
}

bool U256::Bit(int i) const { return (be[31 - i / 8] >> (i % 8)) & 1; }

bool U256::FitsUint(int bits) const {
  for (int i = bits; i < 256; ++i)
    if (Bit(i)) return false;
  return true;
}

bool U256::FitsInt(int bits) const {
  // Bits [bits-1, 255] must all equal the sign bit.
  const bool sign = Bit(255);
  for (int i = bits - 1; i < 255; ++i)
    if (Bit(i) != sign) return false;
  return true;
}

U256 U256::Negated() const {
  U256 r;
  unsigned carry = 1;
  for (int i = 31; i >= 0; --i) {
    const unsigned v = static_cast<std::uint8_t>(~be[i]) + carry;
    r.be[i] = static_cast<std::uint8_t>(v & 0xff);
    carry = v >> 8;
  }
  return r;
}

bool U256::Add(const U256& o, U256* out) const {
  U256 r;
  unsigned carry = 0;
  for (int i = 31; i >= 0; --i) {
    const unsigned v = be[i] + o.be[i] + carry;
    r.be[i] = static_cast<std::uint8_t>(v & 0xff);
    carry = v >> 8;
  }
  if (carry) return false;
  *out = r;
  return true;
}

bool U256::ShiftLeft(int bits, U256* out) const {
  if (bits < 0 || bits > 255) return false;
  for (int i = 256 - bits; i < 256; ++i)
    if (Bit(i)) return false;
  U256 r;
  for (int i = 0; i + bits < 256; ++i)
    if (Bit(i)) r.be[31 - (i + bits) / 8] |= static_cast<std::uint8_t>(1u << ((i + bits) % 8));
  *out = r;
  return true;
}

std::string U256::ToDecimal() const {
  std::array<std::uint8_t, 32> n = be;
  std::string digits;
  auto zero = [&] { return std::all_of(n.begin(), n.end(), [](std::uint8_t b) { return b == 0; }); };
  if (zero()) return "0";
  while (!zero()) {
    unsigned rem = 0;  // long division by 10
    for (auto& b : n) {
      const unsigned cur = rem * 256u + b;
      b = static_cast<std::uint8_t>(cur / 10u);
      rem = cur % 10u;
    }
    digits += static_cast<char>('0' + rem);
  }
  std::reverse(digits.begin(), digits.end());
  return digits;
}

std::string U256::ToHex() const {
  static const char kHex[] = "0123456789abcdef";
  std::string s = "0x";
  bool started = false;
  for (const std::uint8_t b : be) {
    if (!started && b == 0) continue;
    if (!started && (b >> 4) == 0) {
      s += kHex[b & 15];
    } else {
      s += kHex[b >> 4];
      s += kHex[b & 15];
    }
    started = true;
  }
  return started ? s : "0x0";
}

}  // namespace imtbl::passport
