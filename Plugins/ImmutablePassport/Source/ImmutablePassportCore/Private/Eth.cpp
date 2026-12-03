#include "ImmutablePassportCore/Eth.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>

namespace imtbl::passport {
namespace {

int HexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool Fail(std::string* err, const std::string& msg) {
  if (err) *err = msg;
  return false;
}

// ---- ABI building blocks (all words are 32 bytes) ----

void PutWord(Bytes* b, const U256& v) { b->insert(b->end(), v.be.begin(), v.be.end()); }
void PutU64(Bytes* b, std::uint64_t v) { PutWord(b, U256::FromU64(v)); }
void PutAddressWord(Bytes* b, const Address& a) {
  b->insert(b->end(), 12, 0);
  b->insert(b->end(), a.begin(), a.end());
}
std::size_t Padded(std::size_t n) { return (n + 31) / 32 * 32; }
// length word, bytes, zero padding to a word boundary.
void PutDynamicBytes(Bytes* b, const Bytes& data) {
  PutU64(b, data.size());
  b->insert(b->end(), data.begin(), data.end());
  b->insert(b->end(), Padded(data.size()) - data.size(), 0);
}

// The part of abi.encode(MetaTx[]) after the leading offset: length, element offsets, elements.
Bytes MetaTxArrayTail(const std::vector<MetaTx>& txs) {
  Bytes tail;
  PutU64(&tail, txs.size());
  std::size_t offset = txs.size() * 32;  // offsets are relative to the end of the length word
  for (const MetaTx& t : txs) {
    PutU64(&tail, offset);
    offset += 7 * 32 + Padded(t.data.size());  // six head words, bytes length word, bytes data
  }
  for (const MetaTx& t : txs) {
    PutU64(&tail, t.delegate_call ? 1 : 0);
    PutU64(&tail, t.revert_on_error ? 1 : 0);
    PutWord(&tail, t.gas_limit);
    PutAddressWord(&tail, t.target);
    PutWord(&tail, t.value);
    PutU64(&tail, 6 * 32);  // offset of `data` within the tuple
    PutDynamicBytes(&tail, t.data);
  }
  return tail;
}

}  // namespace

bool ParseHex(const std::string& in, Bytes* out, bool allow_odd) {
  std::size_t p = 0;
  if (in.size() >= 2 && in[0] == '0' && (in[1] == 'x' || in[1] == 'X')) p = 2;
  std::size_t n = in.size() - p;
  if (n % 2 != 0 && !allow_odd) return false;
  Bytes r;
  r.reserve((n + 1) / 2);
  std::size_t i = p;
  if (n % 2 != 0) {
    const int v = HexVal(in[i++]);
    if (v < 0) return false;
    r.push_back(static_cast<std::uint8_t>(v));
  }
  for (; i < in.size(); i += 2) {
    const int hi = HexVal(in[i]), lo = HexVal(in[i + 1]);
    if (hi < 0 || lo < 0) return false;
    r.push_back(static_cast<std::uint8_t>(hi * 16 + lo));
  }
  *out = std::move(r);
  return true;
}

std::string ToHex0x(const std::uint8_t* data, std::size_t len) { return "0x" + HexEncode(data, len); }

bool ParseAddress(const std::string& s, Address* out) {
  if (s.size() != 42 || s[0] != '0' || s[1] != 'x') return false;
  Bytes b;
  if (!ParseHex(s, &b) || b.size() != 20) return false;
  Address a;
  std::copy(b.begin(), b.end(), a.begin());
  bool has_upper = false, has_lower = false;
  for (std::size_t i = 2; i < s.size(); ++i) {
    if (s[i] >= 'A' && s[i] <= 'F') has_upper = true;
    if (s[i] >= 'a' && s[i] <= 'f') has_lower = true;
  }
  if (has_upper && has_lower && ToChecksumAddress(a) != s) return false;
  *out = a;
  return true;
}

std::string ToChecksumAddress(const Address& a) {
  const std::string hex = HexEncode(a.data(), a.size());
  const Hash32 h = Keccak256(hex);
  std::string r = "0x";
  for (std::size_t i = 0; i < hex.size(); ++i) {
    const int nibble = (i % 2 == 0) ? (h[i / 2] >> 4) : (h[i / 2] & 15);
    r += (hex[i] >= 'a' && nibble >= 8) ? static_cast<char>(hex[i] - 32) : hex[i];
  }
  return r;
}

Bytes EncodeMetaTxArray(const std::vector<MetaTx>& txs) {
  Bytes out;
  PutU64(&out, 32);
  const Bytes tail = MetaTxArrayTail(txs);
  out.insert(out.end(), tail.begin(), tail.end());
  return out;
}

Hash32 DigestOfTxsAndNonce(const U256& nonce, const std::vector<MetaTx>& txs) {
  Bytes b;
  PutWord(&b, nonce);
  PutU64(&b, 64);
  const Bytes tail = MetaTxArrayTail(txs);
  b.insert(b.end(), tail.begin(), tail.end());
  return Keccak256(b);
}

Hash32 SubDigestHash(const U256& chain_id, const Address& wallet, const Hash32& digest) {
  Bytes b = {0x19, 0x01};
  PutWord(&b, chain_id);
  b.insert(b.end(), wallet.begin(), wallet.end());
  b.insert(b.end(), digest.begin(), digest.end());
  return Keccak256(b);
}

Bytes EncodeExecuteCall(const std::vector<MetaTx>& txs, const U256& nonce, const Bytes& signature) {
  static const Hash32 selector = Keccak256(std::string("execute((bool,bool,uint256,address,uint256,bytes)[],uint256,bytes)"));
  const Bytes tail = MetaTxArrayTail(txs);
  Bytes out(selector.begin(), selector.begin() + 4);
  PutU64(&out, 3 * 32);
  PutWord(&out, nonce);
  PutU64(&out, 3 * 32 + tail.size());
  out.insert(out.end(), tail.begin(), tail.end());
  PutDynamicBytes(&out, signature);
  return out;
}

bool EncodeNonce(const U256& space, const U256& n, U256* out) {
  U256 shifted;
  return space.ShiftLeft(96, &shifted) && shifted.Add(n, out);
}

Hash32 HashPersonalMessage(const std::string& utf8) {
  const std::string prefix = "\x19" "Ethereum Signed Message:\n" + std::to_string(utf8.size());
  return Keccak256(prefix + utf8);
}

// ---- EIP-712 ----

namespace {

struct Field {
  std::string name, type;
};
using TypeMap = std::map<std::string, std::vector<Field>>;

struct Typed {
  TypeMap types;
  std::string* err;
};

bool ParseInteger(const Value& v, bool is_signed, int bits, U256* out, std::string* err) {
  U256 mag;
  bool negative = false;
  if (const std::int64_t* i = v.AsInt()) {
    negative = *i < 0;
    const std::uint64_t m = negative ? 0 - static_cast<std::uint64_t>(*i) : static_cast<std::uint64_t>(*i);
    mag = U256::FromU64(m);
  } else if (const double* d = v.AsDouble()) {
    // JSON numbers beyond 2^53 have already lost digits; refuse rather than sign a different value.
    if (!std::isfinite(*d) || *d != std::floor(*d) || std::fabs(*d) > 9007199254740992.0)
      return Fail(err, "number is not an exact integer; pass large values as strings");
    negative = *d < 0;
    mag = U256::FromU64(static_cast<std::uint64_t>(std::fabs(*d)));
  } else if (const std::string* s = v.AsString()) {
    std::string digits = *s;
    if (!digits.empty() && digits[0] == '-') {
      negative = true;
      digits.erase(0, 1);
      if (digits.size() > 1 && digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X'))
        return Fail(err, "invalid integer");
    }
    const bool hex = digits.size() > 2 && digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X');
    if (!(hex ? U256::FromHex(digits, &mag) : U256::FromDecimal(digits, &mag))) return Fail(err, "invalid integer");
  } else {
    return Fail(err, "expected an integer");
  }
  if (negative) {
    if (!is_signed && !mag.IsZero()) return Fail(err, "negative value for an unsigned type");
    // -2^255 is the smallest 256-bit value; anything larger in magnitude would wrap when negated.
    if (mag.Bit(255)) {
      U256 min_mag;
      min_mag.be[0] = 0x80;
      if (mag != min_mag) return Fail(err, "integer out of range");
    }
    mag = mag.Negated();
  }
  if (!(is_signed ? mag.FitsInt(bits) : mag.FitsUint(bits))) return Fail(err, "integer out of range");
  *out = mag;
  return true;
}

}  // namespace

bool ParseUint256(const Value& v, U256* out, std::string* err) { return ParseInteger(v, false, 256, out, err); }

namespace {

// "uint"/"int" or "uintN"/"intN" with N a multiple of 8 up to 256.
bool IsIntegerType(const std::string& t, bool* is_signed, int* bits) {
  const bool u = t.rfind("uint", 0) == 0;
  const bool i = !u && t.rfind("int", 0) == 0;
  if (!u && !i) return false;
  const std::string rest = t.substr(u ? 4 : 3);
  *is_signed = i;
  if (rest.empty()) { *bits = 256; return true; }
  if (rest.size() > 3 || rest[0] == '0') return false;
  int n = 0;
  for (char c : rest) {
    if (c < '0' || c > '9') return false;
    n = n * 10 + (c - '0');
  }
  if (n < 8 || n > 256 || n % 8 != 0) return false;
  *bits = n;
  return true;
}

bool IsFixedBytesType(const std::string& t, int* n) {
  if (t.rfind("bytes", 0) != 0 || t.size() == 5 || t.size() > 7) return false;
  int v = 0;
  for (std::size_t i = 5; i < t.size(); ++i) {
    if (t[i] < '0' || t[i] > '9') return false;
    v = v * 10 + (t[i] - '0');
  }
  if (v < 1 || v > 32 || (t[5] == '0')) return false;
  *n = v;
  return true;
}

// Type name without any array suffix (viem: match(/^\w*/)).
std::string BaseName(const std::string& t) {
  std::size_t i = 0;
  while (i < t.size() && (std::isalnum(static_cast<unsigned char>(t[i])) || t[i] == '_')) ++i;
  return t.substr(0, i);
}

void CollectDeps(const Typed& c, const std::string& type, std::vector<std::string>* seen) {
  const std::string base = BaseName(type);
  if (std::find(seen->begin(), seen->end(), base) != seen->end()) return;
  const auto it = c.types.find(base);
  if (it == c.types.end()) return;
  seen->push_back(base);
  for (const Field& f : it->second) CollectDeps(c, f.type, seen);
}

bool EncodeType(const Typed& c, const std::string& primary, std::string* out) {
  if (c.types.find(primary) == c.types.end()) return Fail(c.err, "unknown type: " + primary);
  std::vector<std::string> deps;
  CollectDeps(c, primary, &deps);
  deps.erase(std::remove(deps.begin(), deps.end(), primary), deps.end());
  std::sort(deps.begin(), deps.end());
  deps.insert(deps.begin(), primary);
  std::string r;
  for (const std::string& d : deps) {
    r += d + "(";
    const auto& fields = c.types.at(d);
    for (std::size_t i = 0; i < fields.size(); ++i) {
      if (i) r += ",";
      r += fields[i].type + " " + fields[i].name;
    }
    r += ")";
  }
  *out = r;
  return true;
}

bool HashStruct(const Typed& c, const std::string& primary, const Value& data, Hash32* out);

// Encodes one field into its 32-byte word (atomic value, or hash for dynamic types, structs and arrays).
bool EncodeField(const Typed& c, const std::string& type, const Value& value, Bytes* word) {
  if (c.types.count(type)) {
    Hash32 h;
    if (!HashStruct(c, type, value, &h)) return false;
    word->insert(word->end(), h.begin(), h.end());
    return true;
  }
  if (!type.empty() && type.back() == ']') {
    const std::size_t lb = type.rfind('[');
    if (lb == std::string::npos) return Fail(c.err, "malformed type: " + type);
    const std::string inner = type.substr(0, lb);
    const std::string size_text = type.substr(lb + 1, type.size() - lb - 2);
    const Value::Array* arr = value.AsArray();
    if (!arr) return Fail(c.err, "expected an array for " + type);
    if (!size_text.empty()) {
      U256 n;
      if (!U256::FromDecimal(size_text, &n) || !n.FitsUint(32)) return Fail(c.err, "malformed type: " + type);
      std::uint64_t want = 0;
      for (int i = 28; i < 32; ++i) want = want * 256 + n.be[i];
      if (arr->size() != want) return Fail(c.err, "array length mismatch for " + type);
    }
    Bytes joined;
    for (const Value& item : *arr)
      if (!EncodeField(c, inner, item, &joined)) return false;
    const Hash32 h = Keccak256(joined);
    word->insert(word->end(), h.begin(), h.end());
    return true;
  }
  const std::string* s = value.AsString();
  if (type == "string") {
    if (!s) return Fail(c.err, "expected a string");
    const Hash32 h = Keccak256(*s);
    word->insert(word->end(), h.begin(), h.end());
    return true;
  }
  if (type == "bytes") {
    Bytes b;
    if (!s || s->rfind("0x", 0) != 0 || !ParseHex(*s, &b, true)) return Fail(c.err, "expected 0x-prefixed hex bytes");
    const Hash32 h = Keccak256(b);
    word->insert(word->end(), h.begin(), h.end());
    return true;
  }
  if (type == "bool") {
    const bool* b = value.AsBool();
    if (!b) return Fail(c.err, "expected a boolean");
    word->insert(word->end(), 31, 0);
    word->push_back(*b ? 1 : 0);
    return true;
  }
  if (type == "address") {
    Address a;
    if (!s || !ParseAddress(*s, &a)) return Fail(c.err, "invalid address");
    PutAddressWord(word, a);
    return true;
  }
  int n = 0;
  if (IsFixedBytesType(type, &n)) {
    Bytes b;
    if (!s || s->rfind("0x", 0) != 0 || !ParseHex(*s, &b) || b.size() != static_cast<std::size_t>(n))
      return Fail(c.err, "expected " + std::to_string(n) + " bytes of 0x-prefixed hex for " + type);
    word->insert(word->end(), b.begin(), b.end());
    word->insert(word->end(), 32 - b.size(), 0);
    return true;
  }
  bool is_signed = false;
  int bits = 0;
  if (IsIntegerType(type, &is_signed, &bits)) {
    U256 v;
    if (!ParseInteger(value, is_signed, bits, &v, c.err)) return false;
    PutWord(word, v);
    return true;
  }
  return Fail(c.err, "unsupported type: " + type);
}

bool HashStruct(const Typed& c, const std::string& primary, const Value& data, Hash32* out) {
  const auto it = c.types.find(primary);
  if (it == c.types.end()) return Fail(c.err, "unknown type: " + primary);
  if (!data.IsObject()) return Fail(c.err, "expected an object for " + primary);
  std::string encoded_type;
  if (!EncodeType(c, primary, &encoded_type)) return false;
  Bytes buf;
  const Hash32 type_hash = Keccak256(encoded_type);
  buf.insert(buf.end(), type_hash.begin(), type_hash.end());
  for (const Field& f : it->second) {
    const Value* v = data.Find(f.name);
    if (!v) return Fail(c.err, "missing value for " + primary + "." + f.name);
    if (!EncodeField(c, f.type, *v, &buf)) return false;
  }
  *out = Keccak256(buf);
  return true;
}

}  // namespace

bool HashTypedData(const Value& typed, Hash32* out, std::string* err) {
  const Value* types_v = typed.Find("types");
  const Value* domain_v = typed.Find("domain");
  const Value* primary_v = typed.Find("primaryType");
  const Value* message_v = typed.Find("message");
  if (!types_v || !domain_v || !primary_v || !message_v || !types_v->IsObject() || !domain_v->IsObject() ||
      !primary_v->AsString())
    return Fail(err, "typed data needs types, domain, primaryType and message");

  Typed c{{}, err};
  for (const auto& m : *types_v->AsObject()) {
    if (m.first == "EIP712Domain") continue;  // always derived from the domain itself
    const Value::Array* fields = m.second.AsArray();
    if (!fields) return Fail(err, "malformed type definition: " + m.first);
    std::vector<Field> fs;
    for (const Value& f : *fields) {
      const Value* name = f.Find("name");
      const Value* type = f.Find("type");
      if (!name || !type || !name->AsString() || !type->AsString()) return Fail(err, "malformed field in " + m.first);
      fs.push_back({*name->AsString(), *type->AsString()});
    }
    c.types[m.first] = std::move(fs);
  }

  // Domain type: the fields the domain actually carries, in the standard order.
  std::vector<Field> dom;
  auto present = [&](const char* k) { return domain_v->Find(k); };
  if (const Value* v = present("name"); v && v->AsString()) dom.push_back({"name", "string"});
  if (const Value* v = present("version"); v && v->AsString() && !v->AsString()->empty()) dom.push_back({"version", "string"});
  if (const Value* v = present("chainId"); v && (v->AsInt() || v->AsDouble())) dom.push_back({"chainId", "uint256"});
  if (const Value* v = present("verifyingContract"); v && v->AsString() && !v->AsString()->empty()) dom.push_back({"verifyingContract", "address"});
  if (const Value* v = present("salt"); v && v->AsString() && !v->AsString()->empty()) dom.push_back({"salt", "bytes32"});
  c.types["EIP712Domain"] = dom;

  Hash32 domain_hash;
  if (!HashStruct(c, "EIP712Domain", *domain_v, &domain_hash)) return false;

  Bytes buf = {0x19, 0x01};
  buf.insert(buf.end(), domain_hash.begin(), domain_hash.end());
  const std::string& primary = *primary_v->AsString();
  if (primary != "EIP712Domain") {
    Hash32 struct_hash;
    if (!HashStruct(c, primary, *message_v, &struct_hash)) return false;
    buf.insert(buf.end(), struct_hash.begin(), struct_hash.end());
  }
  *out = Keccak256(buf);
  return true;
}

// ---- Sequence v1 signatures ----

Bytes EncodeSequenceSignature(std::uint16_t threshold, const std::vector<SequenceSigner>& signers) {
  Bytes out = {static_cast<std::uint8_t>(threshold >> 8), static_cast<std::uint8_t>(threshold & 0xff)};
  for (const SequenceSigner& s : signers) {
    out.push_back(static_cast<std::uint8_t>(s.kind));
    out.push_back(s.weight);
    if (s.kind == SequenceSigner::Kind::kAddress) {
      out.insert(out.end(), s.address.begin(), s.address.end());
    } else if (s.kind == SequenceSigner::Kind::kDynamic) {
      out.insert(out.end(), s.address.begin(), s.address.end());
      out.push_back(static_cast<std::uint8_t>(s.signature.size() >> 8));
      out.push_back(static_cast<std::uint8_t>(s.signature.size() & 0xff));
      out.insert(out.end(), s.signature.begin(), s.signature.end());
    } else {
      out.insert(out.end(), s.signature.begin(), s.signature.end());
    }
  }
  return out;
}

bool DecodeSequenceSignature(const Bytes& in, std::uint16_t* threshold, std::vector<SequenceSigner>* signers,
                             std::string* err) {
  if (in.size() < 2) return Fail(err, "signature too short");
  *threshold = static_cast<std::uint16_t>((in[0] << 8) | in[1]);
  signers->clear();
  std::size_t i = 2;
  auto need = [&](std::size_t n) { return in.size() - i >= n; };
  while (i < in.size()) {
    if (!need(2)) return Fail(err, "truncated signature part");
    SequenceSigner s;
    const std::uint8_t kind = in[i++];
    s.weight = in[i++];
    if (kind == 0) {
      if (!need(66)) return Fail(err, "truncated EOA signature");
      s.kind = SequenceSigner::Kind::kEoa;
      s.signature.assign(in.begin() + i, in.begin() + i + 66);
      i += 66;
    } else if (kind == 1) {
      if (!need(20)) return Fail(err, "truncated address part");
      s.kind = SequenceSigner::Kind::kAddress;
      s.has_address = true;
      std::copy(in.begin() + i, in.begin() + i + 20, s.address.begin());
      i += 20;
    } else if (kind == 2) {
      if (!need(22)) return Fail(err, "truncated dynamic signature");
      s.kind = SequenceSigner::Kind::kDynamic;
      s.has_address = true;
      std::copy(in.begin() + i, in.begin() + i + 20, s.address.begin());
      i += 20;
      const std::size_t size = (static_cast<std::size_t>(in[i]) << 8) | in[i + 1];
      i += 2;
      if (!need(size)) return Fail(err, "truncated dynamic signature");
      s.signature.assign(in.begin() + i, in.begin() + i + size);
      i += size;
    } else {
      return Fail(err, "unknown signature part type " + std::to_string(kind));
    }
    signers->push_back(std::move(s));
  }
  return true;
}

Bytes EncodeOwnerSignature(const Bytes& sig65) {
  SequenceSigner s;
  s.weight = 1;
  s.signature = sig65;
  s.signature.push_back(0x02);  // eth_sign flag: the signer signed the digest with the personal-message prefix
  return EncodeSequenceSignature(1, {s});
}

bool PackSignatures(const Bytes& sig65, const Address& owner, const std::string& relayer_sig, Bytes* out,
                    std::string* err) {
  if (sig65.size() != 65) return Fail(err, "owner signature must be 65 bytes");
  Bytes relayer;
  if (!ParseHex(relayer_sig, &relayer)) return Fail(err, "relayer signature is not valid hex");
  relayer.insert(relayer.begin(), 2, 0);  // the relayer omits the threshold; give the decoder a zero one
  std::uint16_t ignored = 0;
  std::vector<SequenceSigner> signers;
  if (!DecodeSequenceSignature(relayer, &ignored, &signers, err)) return false;

  SequenceSigner mine;
  mine.weight = 1;
  mine.has_address = true;
  mine.address = owner;
  mine.signature = sig65;
  mine.signature.push_back(0x02);
  signers.push_back(std::move(mine));

  // Order by address (parts without one sort as zero), matching the wallet's image hash.
  std::stable_sort(signers.begin(), signers.end(), [](const SequenceSigner& a, const SequenceSigner& b) {
    return a.address < b.address;  // value-initialised zero when absent
  });
  *out = EncodeSequenceSignature(2, signers);
  return true;
}

}  // namespace imtbl::passport
