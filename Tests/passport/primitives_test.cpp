#include "check.h"
#include "fakes.h"
#include "ImmutablePassportCore/Jwt.h"

using namespace fakes;

namespace {
std::string Hex(const std::array<std::uint8_t, 32>& h) { return HexEncode(h.data(), h.size()); }
std::string B64(const std::string& s) { return Base64UrlEncode(reinterpret_cast<const std::uint8_t*>(s.data()), s.size()); }
}  // namespace

// FIPS 180-4 / NIST test vectors. They also validate the round-constant table.
TEST(Sha256_known_vectors) {
  CHECK_EQ(Hex(TestSha256("")), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK_EQ(Hex(TestSha256("abc")), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK_EQ(Hex(TestSha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
           "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  CHECK_EQ(Hex(TestSha256(std::string(1000, 'a'))),
           "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
}

// RFC 7636 appendix B.
TEST(Pkce_rfc7636_vector) {
  const auto h = TestSha256("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk");
  CHECK_EQ(Base64UrlEncode(h.data(), h.size()), "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM");
}

TEST(Base64Url_round_trip_and_strictness) {
  CHECK_EQ(B64("f"), "Zg");
  CHECK_EQ(B64("fo"), "Zm8");
  CHECK_EQ(B64("foo"), "Zm9v");
  CHECK_EQ(B64(""), "");
  Bytes out;
  CHECK_TRUE(Base64UrlDecode("Zm9vYg", &out));
  CHECK_EQ(std::string(out.begin(), out.end()), "foob");
  CHECK_TRUE(!Base64UrlDecode("Zm9v=", &out));
  CHECK_TRUE(!Base64UrlDecode("Zm+v", &out));
  CHECK_TRUE(!Base64UrlDecode("Zm9v Yg", &out));
  CHECK_TRUE(!Base64UrlDecode("Z", &out));
}

TEST(ConstantTimeEqual_basic) {
  CHECK_TRUE(ConstantTimeEqual("abc", "abc"));
  CHECK_TRUE(!ConstantTimeEqual("abc", "abd"));
  CHECK_TRUE(!ConstantTimeEqual("abc", "ab"));
}

TEST(Percent_encode_decode) {
  CHECK_EQ(PercentEncode("a b&c=d/é"), "a%20b%26c%3Dd%2F%C3%A9");
  std::string out;
  CHECK_TRUE(PercentDecode("a%20b+c%C3%A9", &out));
  CHECK_EQ(out, "a b cé");
  CHECK_TRUE(!PercentDecode("a%2", &out));
  CHECK_TRUE(!PercentDecode("a%zz", &out));
  CHECK_TRUE(!PercentDecode("%", &out));
  CHECK_EQ(BuildQuery({{"email", "a+b@x.com"}, {"k", "v w"}}), "email=a%2Bb%40x.com&k=v%20w");
}

TEST(ParseRedirect_success_and_decoding) {
  auto r = ParseRedirect("myapp://callback?code=a%2Fb&state=xyz&extra=1", "myapp://callback");
  CHECK_TRUE(r.ok);
  CHECK_EQ(r.code, "a/b");
  CHECK_EQ(r.state, "xyz");
  r = ParseRedirect("myapp://callback/?code=c&state=s#frag", "myapp://callback");
  CHECK_TRUE(r.ok);
  CHECK_EQ(r.code, "c");
}

TEST(ParseRedirect_rejections) {
  CHECK_TRUE(!ParseRedirect("other://callback?code=c", "myapp://callback").matched);
  CHECK_TRUE(!ParseRedirect("myapp://callbackevil?code=c", "myapp://callback").matched);
  CHECK_TRUE(!ParseRedirect("myapp://callback/deeper?code=c", "myapp://callback").matched);
  auto dup = ParseRedirect("myapp://callback?code=a&code=b&state=s", "myapp://callback");
  CHECK_TRUE(dup.matched && !dup.ok);
  auto bad = ParseRedirect("myapp://callback?code=%zz&state=s", "myapp://callback");
  CHECK_TRUE(bad.matched && !bad.ok);
  auto err = ParseRedirect("myapp://callback?error=access_denied&error_description=No+thanks", "myapp://callback");
  CHECK_TRUE(err.ok);
  CHECK_EQ(err.error, "access_denied");
  CHECK_EQ(err.error_description, "No thanks");
  auto none = ParseRedirect("myapp://callback", "myapp://callback");
  CHECK_TRUE(none.ok && none.code.empty());
}

TEST(Jwt_decode) {
  Value v;
  CHECK_TRUE(DecodeJwtPayload(MakeJwt(Value::MakeObject().Set("sub", "x")), &v));
  CHECK_EQ(*v.Find("sub")->AsString(), "x");
  CHECK_TRUE(!DecodeJwtPayload("only.two", &v));
  CHECK_TRUE(!DecodeJwtPayload("a.b.c.d", &v));
  CHECK_TRUE(!DecodeJwtPayload("a.!!!.c", &v));
  CHECK_TRUE(!DecodeJwtPayload("a." + B64("[1]") + ".c", &v));
  CHECK_TRUE(!DecodeJwtPayload("a." + B64("not json") + ".c", &v));
}
