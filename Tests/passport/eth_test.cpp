// Every encoding and digest below is compared with output computed by viem (Tests/passport/golden/gen.mjs).
#include <fstream>
#include <sstream>

#include "ImmutablePassportCore/Eth.h"
#include "check.h"

using namespace imtbl::passport;

namespace {

const Value& Golden() {
  static Value v = [] {
    std::ifstream f(GOLDEN_JSON_PATH);
    std::stringstream ss;
    ss << f.rdbuf();
    Value out;
    if (!Value::Parse(ss.str(), &out)) {
      std::cerr << "cannot read " << GOLDEN_JSON_PATH << "\n";
      std::abort();
    }
    return out;
  }();
  return v;
}

const Value::Array& Section(const char* name) { return *Golden().Find(name)->AsArray(); }
std::string S(const Value& v, const char* key) { return *v.Find(key)->AsString(); }

Bytes Hex(const std::string& s) {
  Bytes b;
  CHECK_TRUE(ParseHex(s, &b));
  return b;
}
Address Addr(const std::string& s) {
  Address a;
  CHECK_TRUE(ParseAddress(s, &a));
  return a;
}
U256 Dec(const std::string& s) {
  U256 u;
  CHECK_TRUE(U256::FromDecimal(s, &u));
  return u;
}

std::vector<MetaTx> Txs(const Value& set) {
  std::vector<MetaTx> txs;
  for (const Value& t : *set.Find("txs")->AsArray()) {
    MetaTx m;
    m.delegate_call = *t.Find("delegateCall")->AsBool();
    m.revert_on_error = *t.Find("revertOnError")->AsBool();
    m.gas_limit = Dec(S(t, "gasLimit"));
    m.target = Addr(S(t, "to"));
    m.value = Dec(S(t, "value"));
    m.data = Hex(S(t, "data"));
    txs.push_back(std::move(m));
  }
  return txs;
}

}  // namespace

TEST(Eth_meta_transaction_encodings_match_viem) {
  for (const Value& set : Section("txsets")) {
    const std::vector<MetaTx> txs = Txs(set);
    const U256 nonce = Dec(S(set, "nonce"));
    const Hash32 digest = DigestOfTxsAndNonce(nonce, txs);
    CHECK_EQ(ToHex0x(EncodeMetaTxArray(txs)), S(set, "encodedTxs"));
    CHECK_EQ(ToHex0x(digest), S(set, "digest"));
    CHECK_EQ(ToHex0x(SubDigestHash(Dec(S(set, "chainId")), Addr(S(set, "wallet")), digest)), S(set, "subDigestHash"));
    const Bytes owner_sig = EncodeOwnerSignature(Hex(S(set, "sig65")));
    CHECK_EQ(ToHex0x(owner_sig), S(set, "ownerSignature"));
    CHECK_EQ(ToHex0x(EncodeExecuteCall(txs, nonce, owner_sig)), S(set, "executeCall"));
  }
}

TEST(Eth_pack_signatures_matches_viem) {
  for (const Value& p : Section("pack")) {
    Bytes out;
    std::string err;
    CHECK_TRUE(PackSignatures(Hex(S(p, "sig65")), Addr(S(p, "owner")), S(p, "relayer"), &out, &err));
    CHECK_EQ(ToHex0x(out), S(p, "packed"));
  }
}

TEST(Eth_pack_signatures_rejects_malformed_input) {
  const Bytes sig65(65, 1);
  const Address owner = Addr("0x7777777777777777777777777777777777777777");
  Bytes out;
  std::string err;
  CHECK_TRUE(!PackSignatures(Bytes(64, 1), owner, "", &out, &err));
  CHECK_TRUE(!PackSignatures(sig65, owner, "zz", &out, &err));
  CHECK_TRUE(!PackSignatures(sig65, owner, "0001" "ab", &out, &err));     // address part cut short
  CHECK_TRUE(!PackSignatures(sig65, owner, "05" "01", &out, &err));       // unknown part type
  CHECK_TRUE(!PackSignatures(sig65, owner, "0201" + std::string(40, '1') + "ffff", &out, &err));  // dynamic length overruns
}

TEST(Eth_personal_message_hash_matches_viem) {
  for (const Value& p : Section("personal")) CHECK_EQ(ToHex0x(HashPersonalMessage(S(p, "message"))), S(p, "hash"));
}

TEST(Eth_typed_data_hash_matches_viem) {
  for (const Value& t : Section("typed")) {
    Hash32 h;
    std::string err;
    CHECK_TRUE(HashTypedData(*t.Find("payload"), &h, &err));
    CHECK_EQ(ToHex0x(h), S(t, "hash"));
  }
}

TEST(Eth_typed_data_rejects_bad_values) {
  auto hash_with = [](const std::string& json) {
    Value v;
    CHECK_TRUE(Value::Parse(json, &v));
    Hash32 h;
    std::string err;
    return HashTypedData(v, &h, &err);
  };
  const std::string head = R"({"domain":{"chainId":1},"primaryType":"T","types":{"T":[{"name":"x","type":)";
  CHECK_TRUE(hash_with(head + R"("uint8"}]},"message":{"x":255}})"));
  CHECK_TRUE(!hash_with(head + R"("uint8"}]},"message":{"x":256}})"));
  CHECK_TRUE(!hash_with(head + R"("uint8"}]},"message":{"x":-1}})"));
  CHECK_TRUE(!hash_with(head + R"("int8"}]},"message":{"x":128}})"));
  CHECK_TRUE(hash_with(head + R"("int8"}]},"message":{"x":-128}})"));
  CHECK_TRUE(!hash_with(head + R"("uint256"}]},"message":{"x":1.5}})"));
  CHECK_TRUE(!hash_with(head + R"("uint256"}]},"message":{"x":1e30}})"));
  CHECK_TRUE(!hash_with(head + R"("uint256"}]},"message":{"x":"115792089237316195423570985008687907853269984665640564039457584007913129639936"}})"));
  CHECK_TRUE(!hash_with(head + R"("int256"}]},"message":{"x":"-57896044618658097711785492504343953926634992332820282019728792003956564819969"}})"));
  CHECK_TRUE(!hash_with(head + R"("address"}]},"message":{"x":"0xAbCdef0000000000000000000000000000000000"}})"));  // bad checksum
  CHECK_TRUE(!hash_with(head + R"("bytes4"}]},"message":{"x":"0xdeadbe"}})"));
  CHECK_TRUE(!hash_with(head + R"("bool"}]},"message":{"x":"true"}})"));
  CHECK_TRUE(!hash_with(head + R"("Missing"}]},"message":{"x":1}})"));
  CHECK_TRUE(!hash_with(head + R"("uint8"}]},"message":{}})"));
  CHECK_TRUE(!hash_with(head + R"("uint8[2]"}]},"message":{"x":[1]}})"));
}

TEST(Eth_addresses_and_checksums_match_viem) {
  for (const Value& a : Section("addrs")) {
    Address addr;
    CHECK_TRUE(ParseAddress(S(a, "lower"), &addr));
    CHECK_EQ(ToChecksumAddress(addr), S(a, "checksum"));
    CHECK_TRUE(ParseAddress(S(a, "checksum"), &addr));
  }
  Address a;
  CHECK_TRUE(!ParseAddress("0xA0b86991c6218b36c1d19D4a2e9Eb0cE3606eB4", &a));   // 39 digits
  CHECK_TRUE(!ParseAddress("a0b86991c6218b36c1d19d4a2e9eb0ce3606eb48", &a));    // no 0x
  CHECK_TRUE(!ParseAddress("0xA0b86991c6218b36c1d19D4a2e9Eb0cE3606eb48", &a));  // checksum case broken
}

TEST(Eth_nonce_encoding_matches_viem) {
  for (const Value& n : Section("nonces")) {
    U256 out;
    CHECK_TRUE(EncodeNonce(Dec(S(n, "space")), Dec(S(n, "n")), &out));
    CHECK_EQ(out.ToDecimal(), S(n, "encoded"));
  }
  U256 out;
  CHECK_TRUE(!EncodeNonce(U256::FromU64(1).Negated(), U256::FromU64(0), &out));  // space too large to shift
}

TEST(U256_parse_print_and_limits) {
  const std::string max = "115792089237316195423570985008687907853269984665640564039457584007913129639935";
  U256 v;
  CHECK_TRUE(U256::FromDecimal(max, &v));
  CHECK_EQ(v.ToDecimal(), max);
  CHECK_EQ(v.ToHex(), "0x" + std::string(64, 'f'));
  CHECK_TRUE(!U256::FromDecimal("115792089237316195423570985008687907853269984665640564039457584007913129639936", &v));
  CHECK_TRUE(!U256::FromDecimal("", &v));
  CHECK_TRUE(!U256::FromDecimal("12a", &v));
  CHECK_TRUE(U256::FromHex("0x00", &v));
  CHECK_EQ(v.ToHex(), "0x0");
  CHECK_TRUE(U256::FromHex("0xabc", &v));
  CHECK_EQ(v.ToDecimal(), "2748");
  CHECK_EQ(v.ToHex(), "0xabc");
  CHECK_TRUE(!U256::FromHex("0x", &v));
  CHECK_TRUE(!U256::FromHex("0x" + std::string(65, '1'), &v));
  U256 sum;
  CHECK_TRUE(!U256::FromU64(1).Add(U256::FromU64(1).Negated(), &sum));  // 1 + (2^256 - 1) overflows
}

TEST(Base64_standard_alphabet_with_padding) {
  auto b64 = [](const std::string& s) { return Base64Encode(reinterpret_cast<const std::uint8_t*>(s.data()), s.size()); };
  CHECK_EQ(b64(""), "");
  CHECK_EQ(b64("f"), "Zg==");
  CHECK_EQ(b64("fo"), "Zm8=");
  CHECK_EQ(b64("foo"), "Zm9v");
  CHECK_EQ(b64("foobar"), "Zm9vYmFy");
  const std::uint8_t raw[] = {0xfb, 0xff, 0xfe};
  CHECK_EQ(Base64Encode(raw, 3), "+//+");  // RFC 4648 section 4 alphabet, not the URL-safe one
}
