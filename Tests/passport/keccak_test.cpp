#include "ImmutablePassportCore/Crypto.h"
#include "ImmutablePassportCore/Keccak.h"
#include "check.h"

using namespace imtbl::passport;

namespace {
std::string K(std::size_t n) {  // bytes 0,1,2,... mod 256, as in the viem-generated vectors below
  std::vector<uint8_t> v(n);
  for (std::size_t i = 0; i < n; ++i) v[i] = static_cast<uint8_t>(i % 256);
  const Hash32 h = Keccak256(v);
  return HexEncode(h.data(), h.size());
}
}  // namespace

// Expected values come from viem 2.18.8 keccak256(); lengths straddle the 136-byte rate.
TEST(keccak256_matches_viem_across_block_boundaries) {
  CHECK_EQ(K(0), "c5d2460186f7233c927e7db2dcc703c0e500b653ca82273b7bfad8045d85a470");
  CHECK_EQ(K(1), "bc36789e7a1e281436464229828f817d6612f7b477d66591ff96a9e064bcc98a");
  CHECK_EQ(K(135), "cbdfd9dee5faad3818d6b06f95a219fd290b0e1706f6a82e5a595b9ce9faca62");
  CHECK_EQ(K(136), "7ce759f1ab7f9ce437719970c26b0a66ff11fe3e38e17df89cf5d29c7d7f807e");
  CHECK_EQ(K(137), "ac73d4fae68b8453f764007c1a20ce95994187861f0c3227a3a8e99a73a3b1db");
  CHECK_EQ(K(272), "fdf2ec49e749960d3c8521a0219af8d03e30e2b3bf19bd16150ee0eaf133d66e");
  CHECK_EQ(K(1000), "aca79e4146e30eb1c733f6d6060d72471c36ea4e01ebf45d7f4916249c2bbd82");
}
