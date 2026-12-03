#include "ImmutablePassportCore/Keccak.h"

extern "C" {
#include "KeccakSpongeWidth1600.h"
}

namespace imtbl::passport {

Hash32 Keccak256(const uint8_t* data, std::size_t len) {
  Hash32 out{};
  static const uint8_t kEmpty = 0;
  KeccakWidth1600_Sponge(1088, 512, len ? data : &kEmpty, len, 0x01, out.data(), out.size());
  return out;
}

}  // namespace imtbl::passport
