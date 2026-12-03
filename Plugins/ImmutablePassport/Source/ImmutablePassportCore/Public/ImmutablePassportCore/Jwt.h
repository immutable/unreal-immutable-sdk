#pragma once

#include <string>

#include "ImmutablePassportCore/Value.h"

namespace imtbl::passport {

// Decodes the payload of a compact JWT. Does NOT verify a signature: only use it on tokens
// received directly from the token endpoint over TLS (OIDC Core 3.1.3.7), and check the
// claims you rely on. Returns false unless the token has three segments and the payload
// is a JSON object.
bool DecodeJwtPayload(const std::string& token, Value* out);

}  // namespace imtbl::passport
