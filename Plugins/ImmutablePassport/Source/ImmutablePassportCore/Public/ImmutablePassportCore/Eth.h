#pragma once
// Ethereum / Sequence wire formats the Passport wallet needs. Pure functions over bytes; no I/O.
// Every function is checked byte for byte against viem 2.x in Tests/passport (golden vectors).
//
// Functions that can fail return false and set *err; they never throw (the core builds without exceptions).
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "ImmutablePassportCore/Crypto.h"
#include "ImmutablePassportCore/Keccak.h"
#include "ImmutablePassportCore/U256.h"
#include "ImmutablePassportCore/Value.h"

namespace imtbl::passport {

using Address = std::array<std::uint8_t, 20>;

// "0x"-optional hex to bytes. Odd digit counts are left-padded with a zero (as viem does) only when allow_odd.
bool ParseHex(const std::string& s, Bytes* out, bool allow_odd = false);
std::string ToHex0x(const std::uint8_t* data, std::size_t len);
inline std::string ToHex0x(const Bytes& b) { return ToHex0x(b.data(), b.size()); }
inline std::string ToHex0x(const Hash32& h) { return ToHex0x(h.data(), h.size()); }

// 20 bytes of hex. Mixed-case input must carry a valid EIP-55 checksum (viem rejects it otherwise);
// all-lowercase or all-uppercase is accepted.
bool ParseAddress(const std::string& s, Address* out);
std::string ToChecksumAddress(const Address& a);

// JSON integer to uint256: a JSON number that is an exact integer, a decimal string, or a 0x hex string.
bool ParseUint256(const Value& v, U256* out, std::string* err);

// One entry of the wallet contract's execute(...) array.
struct MetaTx {
  bool delegate_call = false;
  bool revert_on_error = false;
  U256 gas_limit;
  Address target{};
  U256 value;
  Bytes data;
};

// abi.encode(MetaTx[]).
Bytes EncodeMetaTxArray(const std::vector<MetaTx>& txs);
// keccak256(abi.encode(uint256 nonce, MetaTx[])).
Hash32 DigestOfTxsAndNonce(const U256& nonce, const std::vector<MetaTx>& txs);
// keccak256(0x1901 ‖ chainId ‖ wallet ‖ digest): the 32 bytes the wallet's owner key signs.
Hash32 SubDigestHash(const U256& chain_id, const Address& wallet, const Hash32& digest);
// calldata for execute(MetaTx[] txs, uint256 nonce, bytes signature).
Bytes EncodeExecuteCall(const std::vector<MetaTx>& txs, const U256& nonce, const Bytes& signature);
// nonce = space << 96 + n (the wallet packs a nonce space into the high bits). False on overflow.
bool EncodeNonce(const U256& space, const U256& n, U256* out);

// EIP-191 personal_sign hash of UTF-8 text.
Hash32 HashPersonalMessage(const std::string& utf8);
// EIP-712 hash of {types, domain, primaryType, message} (an EIP712Domain entry in types is ignored; the domain
// type is derived from the domain's own fields, as viem does).
bool HashTypedData(const Value& typed_data, Hash32* out, std::string* err);

// Sequence v1 signature parts.
struct SequenceSigner {
  enum class Kind : std::uint8_t { kEoa = 0, kAddress = 1, kDynamic = 2 };
  Kind kind = Kind::kEoa;
  std::uint8_t weight = 0;
  bool has_address = false;  // always true for kAddress/kDynamic; for kEoa it is only a sort key
  Address address{};
  Bytes signature;  // kEoa: exactly 66 bytes (r,s,v,flag); kDynamic: any length up to 65535; unused for kAddress
};
Bytes EncodeSequenceSignature(std::uint16_t threshold, const std::vector<SequenceSigner>& signers);
bool DecodeSequenceSignature(const Bytes& in, std::uint16_t* threshold, std::vector<SequenceSigner>* signers,
                             std::string* err);

// Single-owner transaction signature: threshold 1, one EOA part of weight 1 over `sig65 ‖ 0x02`.
Bytes EncodeOwnerSignature(const Bytes& sig65);
// Adds the owner's signature to the relayer's and sorts parts by address (threshold 2), for typed data and
// personal_sign. `relayer_sig` is the relayer's hex (with or without 0x) without the threshold prefix.
bool PackSignatures(const Bytes& sig65, const Address& owner, const std::string& relayer_sig, Bytes* out,
                    std::string* err);

}  // namespace imtbl::passport
