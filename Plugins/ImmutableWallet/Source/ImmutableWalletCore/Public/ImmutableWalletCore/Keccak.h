#pragma once
// Keccak-256 as used by Ethereum (padding 0x01, not NIST SHA3-256). Implemented by vendored XKCP, not by us.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace imtbl::passport {

using Hash32 = std::array<uint8_t, 32>;

Hash32 Keccak256(const uint8_t* data, std::size_t len);
inline Hash32 Keccak256(const std::vector<uint8_t>& v) { return Keccak256(v.data(), v.size()); }
inline Hash32 Keccak256(const std::string& s) { return Keccak256(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }

}  // namespace imtbl::passport
