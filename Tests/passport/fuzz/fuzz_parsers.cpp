// libFuzzer entry point. Needs clang:
//   clang++ -std=c++17 -fsanitize=fuzzer,address,undefined -I<core>/Public fuzz_parsers.cpp \
//     <core>/Private/{Value,Url,Jwt,Crypto}.cpp -o fuzz_parsers && ./fuzz_parsers -max_total_time=60
#include <cstddef>
#include <cstdint>
#include <string>

#include "ImmutablePassportCore/Jwt.h"
#include "ImmutablePassportCore/Url.h"
#include "ImmutablePassportCore/Value.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const std::string text(reinterpret_cast<const char*>(data), size);
  imtbl::passport::Value v;
  (void)imtbl::passport::Value::Parse(text, &v);
  (void)imtbl::passport::DecodeJwtPayload(text, &v);
  (void)imtbl::passport::ParseRedirect(text, "com.game://callback");
  std::string out;
  (void)imtbl::passport::PercentDecode(text, &out);
  return 0;
}
