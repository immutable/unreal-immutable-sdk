#include <cstdint>
#include <string>

#include "ImmutablePassportCore/Jwt.h"
#include "ImmutablePassportCore/Url.h"
#include "ImmutablePassportCore/Value.h"
#include "check.h"

using namespace imtbl::passport;

namespace {
std::string Nested(int depth, char open, char close) {
  return std::string(static_cast<std::size_t>(depth), open) + std::string(static_cast<std::size_t>(depth), close);
}
}  // namespace

TEST(Value_depth_limit_is_64) {
  Value v;
  CHECK_TRUE(Value::Parse(Nested(64, '[', ']'), &v));
  CHECK_TRUE(!Value::Parse(Nested(65, '[', ']'), &v));
  // A hostile 100k-deep document must fail cleanly, not overflow the stack.
  CHECK_TRUE(!Value::Parse(Nested(100000, '[', ']'), &v));
  std::string objs;
  for (int i = 0; i < 100000; ++i) objs += "{\"a\":";
  CHECK_TRUE(!Value::Parse(objs, &v));
}

TEST(Value_rejects_malformed_json) {
  const char* bad[] = {"",        " ",        "{",       "}",         "[1,]",     "{\"a\":}", "{\"a\" 1}",
                       "{a:1}",   "'x'",      "tru",     "nul",       "01",       "1.",       "-",
                       "\"abc",   "\"\\x\"",  "\"\\u12\"", "[1 2]",   "{\"a\":1,}", "{} {}",  "[] x",
                       "\"\\ud800\"", "\x01"};
  for (const char* text : bad) {
    Value v;
    CHECK_TRUE(!Value::Parse(text, &v));
  }
}

TEST(Value_accepts_well_formed_json) {
  Value v;
  CHECK_TRUE(Value::Parse(" {\"a\":[1,2.5,\"x\\n\",true,null],\"b\":{}} ", &v));
  CHECK_TRUE(v.IsObject());
  CHECK_TRUE(v.Find("a") != nullptr && v.Find("a")->IsArray());
  CHECK_TRUE(v.Find("missing") == nullptr);
}

TEST(PercentDecode_rejects_bad_escapes) {
  std::string out;
  CHECK_TRUE(!PercentDecode("%", &out));
  CHECK_TRUE(!PercentDecode("%4", &out));
  CHECK_TRUE(!PercentDecode("%zz", &out));
  CHECK_TRUE(PercentDecode("a%20b+c", &out));
  CHECK_EQ(out, "a b c");
}

TEST(ParseRedirect_hostile_inputs) {
  const std::string expected = "com.game://callback";
  // Someone else's deep link is ignored, not treated as a failed login.
  CHECK_TRUE(!ParseRedirect("com.other://callback?code=x&state=y", expected).matched);
  CHECK_TRUE(!ParseRedirect("com.game://callbackevil?code=x&state=y", expected).matched);
  CHECK_TRUE(!ParseRedirect("", expected).matched);
  // Ours but malformed or ambiguous: matched, never ok.
  const char* bad[] = {"com.game://callback?code=a&code=b&state=s", "com.game://callback?code=a&state=s&state=t",
                       "com.game://callback?code=%zz&state=s",      "com.game://callback?error=a&error=b"};
  for (const char* url : bad) {
    const Redirect r = ParseRedirect(url, expected);
    CHECK_TRUE(r.matched);
    CHECK_TRUE(!r.ok);
  }
  CHECK_TRUE(ParseRedirect("com.game://callback?code=a&state=s", expected).ok);
}

TEST(DecodeJwtPayload_rejects_malformed_tokens) {
  Value v;
  const char* bad[] = {"", ".", "..", "a.b", "a.!!!.c", "a..c", "a.e30.c.d", "a.bm90LWpzb24.c"};
  for (const char* t : bad) CHECK_TRUE(!DecodeJwtPayload(t, &v));
  CHECK_TRUE(DecodeJwtPayload("a.eyJzdWIiOiJ4In0.c", &v));
}

// Deterministic mutation fuzz: no libFuzzer needed, so it runs everywhere, and under ASan/UBSan in CI.
// For coverage-guided runs use fuzz/fuzz_parsers.cpp.
TEST(Parsers_survive_mutated_input) {
  const std::string seeds[] = {"{\"a\":[1,2.5,\"x\\u00e9\",true,null],\"b\":{\"c\":-1e5}}",
                               "com.game://callback?code=abc&state=xyz&error_description=a%20b",
                               "eyJhbGciOiJSUzI1NiJ9.eyJzdWIiOiJ4IiwiZXhwIjoxfQ.sig"};
  std::uint32_t s = 0x12345678u;
  auto next = [&s] { return s = s * 1664525u + 1013904223u; };
  for (const std::string& seed : seeds) {
    for (int i = 0; i < 3000; ++i) {
      std::string m = seed;
      const int edits = 1 + static_cast<int>(next() % 4);
      for (int e = 0; e < edits && !m.empty(); ++e) {
        const std::size_t at = next() % m.size();
        switch (next() % 3) {
          case 0: m[at] = static_cast<char>(next()); break;
          case 1: m.erase(at, 1 + next() % 3); break;
          default: m.insert(at, 1, "{}[]\":,%.\\"[next() % 10]); break;
        }
      }
      Value v;
      (void)Value::Parse(m, &v);
      std::string out;
      (void)PercentDecode(m, &out);
      (void)ParseRedirect(m, "com.game://callback");
      (void)DecodeJwtPayload(m, &v);
    }
  }
}
