#pragma once

#include "ImmutableAuthCore/Export.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace imtbl::passport {

using Bytes = std::vector<std::uint8_t>;

// RFC 4648 section 5, no padding on encode. Decode rejects padding, whitespace and any
// character outside the URL-safe alphabet.
IMTBL_API std::string Base64UrlEncode(const std::uint8_t* data, std::size_t len);
IMTBL_API bool Base64UrlDecode(const std::string& in, Bytes* out);

// RFC 4648 section 4, with padding (the Magic TEE takes message_base64 in this form).
IMTBL_API std::string Base64Encode(const std::uint8_t* data, std::size_t len);

IMTBL_API std::string HexEncode(const std::uint8_t* data, std::size_t len);

// Compares without an early exit on the first differing byte.
IMTBL_API bool ConstantTimeEqual(const std::string& a, const std::string& b);

}  // namespace imtbl::passport
