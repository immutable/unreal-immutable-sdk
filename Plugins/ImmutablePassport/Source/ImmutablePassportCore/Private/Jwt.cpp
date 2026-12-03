#include "ImmutablePassportCore/Jwt.h"

#include "ImmutablePassportCore/Crypto.h"

namespace imtbl::passport {

bool DecodeJwtPayload(const std::string& token, Value* out) {
  const std::size_t a = token.find('.');
  if (a == std::string::npos) return false;
  const std::size_t b = token.find('.', a + 1);
  if (b == std::string::npos || token.find('.', b + 1) != std::string::npos) return false;
  Bytes raw;
  if (!Base64UrlDecode(token.substr(a + 1, b - a - 1), &raw)) return false;
  Value v;
  if (!Value::Parse(std::string(raw.begin(), raw.end()), &v) || !v.IsObject()) return false;
  *out = std::move(v);
  return true;
}

}  // namespace imtbl::passport
