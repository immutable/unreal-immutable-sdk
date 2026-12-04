#pragma once
// 256-bit unsigned integer, big-endian bytes. Only what the wallet needs: parse, print, add, shift, range checks.
// Every operation that can overflow reports it; nothing wraps silently.
#include <array>
#include <cstdint>
#include <string>

namespace imtbl::passport {

struct U256 {
  std::array<std::uint8_t, 32> be{};

  static U256 FromU64(std::uint64_t v);
  // Digits only, no sign, no whitespace. Fails on empty input or a value above 2^256-1.
  static bool FromDecimal(const std::string& s, U256* out);
  // Optional 0x prefix, then 1 to 64 hex digits.
  static bool FromHex(const std::string& s, U256* out);

  bool IsZero() const;
  bool Bit(int i) const;  // bit 0 is the least significant
  // True if the value fits in `bits` bits unsigned (bits in 1..256).
  bool FitsUint(int bits) const;
  // True if the value, read as 256-bit two's complement, fits in `bits` bits signed (bits in 1..256).
  bool FitsInt(int bits) const;
  U256 Negated() const;  // two's complement

  bool Add(const U256& other, U256* out) const;  // false on overflow
  bool ShiftLeft(int bits, U256* out) const;     // false if set bits would be lost

  std::string ToDecimal() const;
  std::string ToHex() const;  // 0x-prefixed minimal quantity ("0x0" for zero)

  bool operator==(const U256& o) const { return be == o.be; }
  bool operator!=(const U256& o) const { return be != o.be; }
};

}  // namespace imtbl::passport
