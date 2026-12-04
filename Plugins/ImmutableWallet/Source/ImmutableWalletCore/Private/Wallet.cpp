#include "ImmutableWalletCore/Wallet.h"

#include <algorithm>
#include <utility>

#include "ImmutableWalletCore/Eth.h"
#include "ImmutableAuthCore/Url.h"

namespace imtbl::passport {
namespace {

using Done = std::function<void(RpcResult)>;
using Headers = std::vector<std::pair<std::string, std::string>>;

const char kNeedsConfirmation[] =
    "Transaction requires confirmation but this functionality is not supported in this environment. Please contact "
    "Immutable support if you need to enable this feature.";
const char kRegisterMessage[] = "Only sign this message from Immutable Passport";

RpcResult Err(int code, std::string msg) {
  RpcResult r;
  r.error.code = code;
  r.error.message = std::move(msg);
  return r;
}
RpcResult Fail(const RpcError& e) {
  RpcResult r;
  r.error = e;
  return r;
}
RpcResult Ok(Value v) {
  RpcResult r;
  r.result = std::move(v);
  return r;
}
RpcError E(int code, std::string msg) { return RpcError{code, std::move(msg)}; }

std::string Preview(const std::string& t) { return t.size() > 100 ? t.substr(0, 50) + "..." + t.substr(t.size() - 50) : t; }
std::string Eip155(const U256& chain) { return "eip155:" + chain.ToDecimal(); }
std::string StrOr(const Value* v, const std::string& fallback = "") {
  const std::string* s = v ? v->AsString() : nullptr;
  return s ? *s : fallback;
}

bool IsHexString(const std::string& s) {
  Bytes b;
  return s.rfind("0x", 0) == 0 && ParseHex(s, &b);
}

bool ValidUtf8(const Bytes& b) {
  for (std::size_t i = 0; i < b.size();) {
    const std::uint8_t c = b[i];
    std::size_t n = 0;
    std::uint32_t cp = 0;
    if (c < 0x80) { ++i; continue; }
    if ((c & 0xe0) == 0xc0) { n = 1; cp = c & 0x1f; }
    else if ((c & 0xf0) == 0xe0) { n = 2; cp = c & 0x0f; }
    else if ((c & 0xf8) == 0xf0) { n = 3; cp = c & 0x07; }
    else return false;
    if (i + n >= b.size()) return false;  // truncated sequence
    for (std::size_t k = 1; k <= n; ++k) {
      if ((b[i + k] & 0xc0) != 0x80) return false;
      cp = (cp << 6) | (b[i + k] & 0x3f);
    }
    if ((n == 1 && cp < 0x80) || (n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000)) return false;  // overlong
    if (cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return false;
    i += n + 1;
  }
  return true;
}

// personal_sign's message: 0x-hex is decoded to text (leading zero bytes dropped), anything else is used as is.
// The TS SDK decodes lossily; signing text other than what the app asked for is worse than refusing, so invalid
// UTF-8 is rejected.
bool MessageToPayload(const std::string& m, std::string* out) {
  Bytes b;
  if (m.rfind("0x", 0) == 0 && ParseHex(m, &b, true)) {
    std::size_t start = 0;
    while (start < b.size() && b[start] == 0) ++start;
    b.erase(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(start));
    if (!ValidUtf8(b)) return false;
    out->assign(b.begin(), b.end());
    return true;
  }
  *out = m;
  return true;
}

struct Planned {  // one meta-transaction plus the strings the guardian is sent verbatim
  MetaTx tx;
  std::string to_text, data_text = "0x";
};

}  // namespace

WalletConfig WalletConfig::Testnet() {
  WalletConfig c;
  c.rpc_url = "https://rpc.testnet.immutable.com";
  c.relayer_url = "https://api.sandbox.immutable.com/relayer-mr";
  c.api_url = "https://api.sandbox.immutable.com";
  c.expected_chain_id = "13473";
  c.passport_domain = "https://passport.sandbox.immutable.com";
  return c;
}

WalletConfig WalletConfig::Mainnet() {
  WalletConfig c;
  c.rpc_url = "https://rpc.immutable.com";
  c.relayer_url = "https://api.immutable.com/relayer-mr";
  c.api_url = "https://api.immutable.com";
  c.expected_chain_id = "13371";
  c.passport_domain = "https://passport.immutable.com";
  return c;
}

bool WalletConfig::Valid(std::string* why) const {
  const std::pair<const char*, const std::string*> urls[] = {
      {"rpc_url", &rpc_url}, {"relayer_url", &relayer_url}, {"api_url", &api_url}, {"tee_url", &tee_url}};
  for (const auto& u : urls) {
    if (u.second->rfind("https://", 0) != 0 || u.second->size() <= 8 || u.second->back() == '/') {
      if (why) *why = std::string(u.first) + " must be an https URL without a trailing slash";
      return false;
    }
  }
  if (!std::all_of(expected_chain_id.begin(), expected_chain_id.end(), [](char ch) { return ch >= '0' && ch <= '9'; })) {
    if (why) *why = "expected_chain_id must be a decimal number or empty";
    return false;
  }
  if (!passport_domain.empty() && (passport_domain.rfind("https://", 0) != 0 || passport_domain.size() <= 8 || passport_domain.back() == '/')) {
    if (why) *why = "passport_domain must be an https URL without a trailing slash, or empty";
    return false;
  }
  U256 cap;
  if (!max_fee_wei.empty() && !U256::FromDecimal(max_fee_wei, &cap)) {
    if (why) *why = "max_fee_wei must be a decimal number or empty";
    return false;
  }
  if (confirmation_poll_interval_seconds <= 0 || confirmation_timeout_seconds <= 0) {
    if (why) *why = "confirmation timings must be positive";
    return false;
  }
  if (fee_token_symbol.empty() || magic_api_key.empty() || magic_provider_id.empty()) {
    if (why) *why = "fee_token_symbol, magic_api_key and magic_provider_id are required";
    return false;
  }
  return true;
}

struct WalletClient::Impl {
  Deps d;
  ConfirmationHandler confirm;
  BrowserOpener open_browser;
  struct Hosted {
    std::uint64_t serial = 0;
    std::function<void(RpcError)> done;  // set while a hosted confirmation is waiting
  } hosted;
  WalletConfig cfg;
  std::string config_error;
  std::shared_ptr<bool> alive = std::make_shared<bool>(true);

  bool has_chain = false;
  U256 chain_id;
  struct Tee {
    bool set = false;
    std::string sub;
    Address address{};
  } tee;

  Impl(Deps deps, WalletConfig c) : d(deps), cfg(std::move(c)) {
    std::string why;
    if (!cfg.Valid(&why)) config_error = why;
  }
  ~Impl() { *alive = false; }

  // Wraps a callback so it does nothing once the client is gone.
  template <class F>
  auto G(F f) {
    return [alive = alive, f = std::move(f)](auto&&... args) {
      if (!*alive) return;
      f(std::forward<decltype(args)>(args)...);
    };
  }

  // ---------------------------------------------------------------- HTTP

  struct HttpJson {
    RpcError net;  // set when there was no HTTP response
    int status = 0;
    Value body;
    bool parsed = false;
    std::string raw;
    bool failed() const { return net.code != 0 || status < 200 || status >= 300; }
  };

  void Send(const char* method, const std::string& url, Headers headers, std::string body,
            std::function<void(HttpJson)> cb) {
    HttpRequest req;
    req.method = method;
    req.url = url;
    req.headers = std::move(headers);
    req.body = std::move(body);
    d.http->Send(std::move(req), G([cb](HttpResponse r) {
                   HttpJson j;
                   if (r.network_error) {
                     j.net = E(kRpcInternalError, "network error: " + r.error);
                   } else {
                     j.status = r.status;
                     j.raw = r.body;
                     j.parsed = Value::Parse(r.body, &j.body);
                   }
                   cb(std::move(j));
                 }));
  }

  static RpcError HttpFail(const std::string& what, const HttpJson& j) {
    if (j.net.code != 0) return E(j.net.code, what + ": " + j.net.message);
    return E(kRpcInternalError, what + " HTTP error: " + std::to_string(j.status) + ". Content: \"" + Preview(j.raw) + "\"");
  }

  static Headers Json(Headers h) {
    h.push_back({"Content-Type", "application/json"});
    return h;
  }

  void JsonRpc(const std::string& url, Headers headers, const std::string& method, Value params, const std::string& what,
               Done cb) {
    Value body = Value::MakeObject();
    body.Set("id", 1);
    body.Set("jsonrpc", "2.0");
    body.Set("method", method);
    body.Set("params", std::move(params));
    Send("POST", url, Json(std::move(headers)), body.ToJson(), [cb, what](HttpJson j) {
      if (j.failed()) return cb(Fail(HttpFail(what, j)));
      if (!j.parsed || !j.body.IsObject())
        return cb(Err(kRpcInternalError, what + " JSON parse error. Content: \"" + Preview(j.raw) + "\""));
      if (const Value* e = j.body.Find("error"); e && !e->IsNull()) {
        int code = kRpcInternalError;
        std::string msg = "error";
        if (const std::string* s = e->AsString()) {
          msg = *s;
        } else if (e->IsObject()) {
          if (const std::int64_t* c = e->Find("code") ? e->Find("code")->AsInt() : nullptr) {
            if (*c != 0 && *c > -1000000 && *c < 1000000) code = static_cast<int>(*c);
          }
          msg = StrOr(e->Find("message"), msg);
        }
        return cb(Err(code, what + ": " + msg));
      }
      const Value* r = j.body.Find("result");
      cb(Ok(r ? *r : Value()));
    });
  }

  // ---------------------------------------------------------------- user and chain

  static RpcError AuthError(const Status& s) {
    if (s.code == ErrorCode::kNotLoggedIn || s.code == ErrorCode::kSessionExpired)
      return E(kRpcUnauthorized, "User not authenticated. Please log in first.");
    return E(kRpcInternalError, "could not get the signed-in user: " + s.message);
  }

  void WithUser(std::function<void(RpcError, User)> cb) {
    d.auth->GetUser(G([cb](UserResult r) {
      if (!r.status.ok()) return cb(AuthError(r.status), User{});
      cb(RpcError{}, std::move(r.user));
    }));
  }

  // The signed-in user, who must already have a registered wallet.
  void WithWalletUser(std::function<void(RpcError, User, Address)> cb) {
    WithUser([cb](RpcError e, User u) {
      if (e.code != 0) return cb(e, User{}, Address{});
      if (!u.has_zkevm) return cb(E(kRpcUnauthorized, "Unauthorised - call eth_requestAccounts first"), User{}, Address{});
      Address a{};
      if (!ParseAddress(u.zkevm_eth_address, &a)) return cb(E(kRpcInternalError, "invalid wallet address in the ID token"), User{}, Address{});
      cb(RpcError{}, std::move(u), a);
    });
  }

  void WithChain(std::function<void(RpcError, U256)> cb) {
    if (has_chain) return cb(RpcError{}, chain_id);
    JsonRpc(cfg.rpc_url, {}, "eth_chainId", Value::MakeArray(), "RPC", G([this, cb](RpcResult r) {
              if (!r.ok()) return cb(r.error, U256{});
              const std::string* s = r.result.AsString();
              U256 c;
              if (!s || !U256::FromHex(*s, &c) || c.IsZero()) return cb(E(kRpcInternalError, "RPC returned an invalid chain id"), U256{});
              if (!cfg.expected_chain_id.empty() && c.ToDecimal() != cfg.expected_chain_id)
                return cb(E(kRpcInternalError, "RPC reported chain " + c.ToDecimal() + " but " + cfg.expected_chain_id + " was expected"), U256{});
              has_chain = true;
              chain_id = c;
              cb(RpcError{}, c);
            }));
  }

  // ---------------------------------------------------------------- Magic TEE (owner key)

  Headers TeeHeaders(const User& u) const {
    return {{"Authorization", "Bearer " + u.id_token},
            {"X-Magic-Chain", "ETH"},
            {"X-Magic-API-Key", cfg.magic_api_key},
            {"X-OIDC-Provider-ID", cfg.magic_provider_id}};
  }

  // The owner address the TEE holds for this user; created on first use (the endpoint is idempotent).
  void EnsureTee(const User& u, std::function<void(RpcError, Address)> cb) {
    auto check_wallet = [u](const Address& a) -> RpcError {
      Address admin;
      if (u.has_zkevm) {
        if (!ParseAddress(u.zkevm_user_admin_address, &admin)) return E(kRpcInternalError, "invalid admin address in the ID token");
        if (admin != a)
          return E(kRpcInternalError, "Wallet address mismatch. TEE address: " + ToChecksumAddress(a) + ", profile address: " + u.zkevm_user_admin_address);
      }
      return RpcError{};
    };
    if (tee.set && tee.sub == u.sub) {
      const RpcError e = check_wallet(tee.address);
      return cb(e, e.code ? Address{} : tee.address);
    }
    if (u.id_token.empty()) return cb(E(kRpcInternalError, "the sign-in response had no ID token"), Address{});
    Send("POST", cfg.tee_url + "/v1/wallet", TeeHeaders(u), "", G([this, cb, u, check_wallet](HttpJson j) {
           if (j.failed()) return cb(HttpFail("MagicTEE: Failed to initialise EOA", j), Address{});
           Address a{};
           if (!j.parsed || !ParseAddress(StrOr(j.body.Find("public_address")), &a))
             return cb(E(kRpcInternalError, "MagicTEE: invalid wallet address in response"), Address{});
           tee.set = true;
           tee.sub = u.sub;
           tee.address = a;
           const RpcError e = check_wallet(a);
           cb(e, e.code ? Address{} : a);
         }));
  }

  // personal-message signature (65 bytes: r, s, v as the TEE returns them) over `text`'s UTF-8 bytes.
  void TeeSignText(const std::string& text, std::function<void(RpcError, Bytes, Address)> cb) {
    WithUser([this, text, cb](RpcError e, User u) {
      if (e.code != 0) return cb(e, Bytes{}, Address{});
      EnsureTee(u, G([this, text, cb, u](RpcError e2, Address signer) {
                  if (e2.code != 0) return cb(e2, Bytes{}, Address{});
                  Value body = Value::MakeObject();
                  body.Set("message_base64", Base64Encode(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
                  Send("POST", cfg.tee_url + "/v1/wallet/sign/message", Json(TeeHeaders(u)), body.ToJson(),
                       G([cb, signer](HttpJson j) {
                         if (j.failed()) return cb(HttpFail("MagicTEE: Failed to sign message using EOA", j), Bytes{}, Address{});
                         Bytes sig;
                         if (!j.parsed || !ParseHex(StrOr(j.body.Find("signature")), &sig) || sig.size() != 65)
                           return cb(E(kRpcInternalError, "MagicTEE: invalid signature in response"), Bytes{}, Address{});
                         cb(RpcError{}, std::move(sig), signer);
                       }));
                }));
    });
  }

  // The wallet contract checks signatures over a 32-byte hash; the TEE signs the hash as 0x-hex text.
  void TeeSignHash(const Hash32& h, std::function<void(RpcError, Bytes, Address)> cb) { TeeSignText(ToHex0x(h), std::move(cb)); }

  // ---------------------------------------------------------------- relayer and guardian

  void Relayer(const std::string& method, Value params, Done cb) {
    WithUser([this, method, params, cb](RpcError e, User u) mutable {
      if (e.code != 0) return cb(Fail(e));
      JsonRpc(cfg.relayer_url + "/v1/transactions", {{"Authorization", "Bearer " + u.access_token}}, method, std::move(params),
              "Relayer", cb);
    });
  }

  // Returns no error only when the guardian approved without needing confirmation. Anything else, including a
  // response that does not say so, is a refusal.
  // What the guardian is evaluating, so a hosted confirmation can name the right page and status endpoint.
  struct ConfirmTarget {
    enum Kind { kTransaction, kErc191, kEip712 } kind = kTransaction;
    std::string address, chain;  // wallet address; eip155:<id>
  };

  void Guardian(const std::string& path, Value body, ConfirmTarget target, std::string summary, std::function<void(RpcError)> cb) {
    const bool is_transaction = target.kind == ConfirmTarget::kTransaction;
    WithUser([this, path, body, is_transaction, target, summary, cb](RpcError e, User u) {
      if (e.code != 0) return cb(e);
      Send("POST", cfg.api_url + path, Json({{"Authorization", "Bearer " + u.access_token}}), body.ToJson(),
           [this, is_transaction, target, summary, cb](HttpJson j) {
             if (j.failed()) {
               if (is_transaction && j.net.code == 0) {
                 if (j.status == 403) return cb(E(kRpcInternalError, "Service unavailable"));
                 if (j.status == 422) {
                   const std::string reason = j.parsed ? StrOr(j.body.Find("message"), "A transaction simulation reverted") : "A transaction simulation reverted";
                   return cb(E(kRpcTransactionReverted, "Transaction will revert: " + reason));
                 }
               }
               const std::string detail = j.net.code ? j.net.message : "Request failed with status code " + std::to_string(j.status);
               return cb(E(kRpcInternalError, std::string(is_transaction ? "Transaction" : "Message") + " failed to validate with error: " + detail));
             }
             const Value* c = j.parsed ? j.body.Find("confirmationRequired") : nullptr;
             const bool* required = c ? c->AsBool() : nullptr;
             if (!required) return cb(E(kRpcInternalError, "the guardian response did not say whether confirmation is required"));
             if (*required) {
               const std::string id = StrOr(j.body.Find(is_transaction ? "transactionId" : "messageId"));
               if (open_browser && !cfg.passport_domain.empty() && !id.empty()) return HostedConfirm(target, id, cb);
               if (!confirm) return cb(E(kRpcTransactionRejected, kNeedsConfirmation));
               // One answer only; a handler that answers twice must not run the flow twice.
               auto answered = std::make_shared<bool>(false);
               ConfirmationRequest req;
               req.is_transaction = is_transaction;
               req.summary = summary;
               return confirm(req, G([answered, cb](bool ok) {
                                if (*answered) return;
                                *answered = true;
                                cb(ok ? RpcError{} : E(kRpcTransactionRejected, "The user declined the confirmation"));
                              }));
             }
             cb(RpcError{});
           });
    });
  }

  // ---------------------------------------------------------------- hosted confirmation

  void EndHosted(std::uint64_t serial, RpcError e) {
    if (hosted.serial != serial || !hosted.done) return;
    auto done = std::move(hosted.done);
    hosted.done = nullptr;
    done(e);
  }

  void HostedConfirm(const ConfirmTarget& t, const std::string& id, std::function<void(RpcError)> cb) {
    if (hosted.done) EndHosted(hosted.serial, E(kRpcTransactionRejected, "Replaced by a newer confirmation request"));
    // Built from the configured domain and server-issued ids only, never from anything the game passes in.
    std::string url = cfg.passport_domain + "/transaction-confirmation/zkevm/";
    if (t.kind == ConfirmTarget::kTransaction) {
      url += "transaction?transactionID=" + PercentEncode(id) + "&etherAddress=" + PercentEncode(t.address) +
             "&chainType=evm&chainID=" + PercentEncode(t.chain);
    } else {
      url += "message?messageID=" + PercentEncode(id) + "&etherAddress=" + PercentEncode(t.address) +
             "&messageType=" + (t.kind == ConfirmTarget::kErc191 ? "erc191" : "eip712");
    }
    if (!open_browser(url)) return cb(E(kRpcInternalError, "could not open the browser for confirmation"));
    const std::uint64_t serial = ++hosted.serial;
    hosted.done = std::move(cb);
    const int polls = static_cast<int>(cfg.confirmation_timeout_seconds / cfg.confirmation_poll_interval_seconds) + 1;
    PollConfirmation(serial, t, id, polls);
  }

  void PollConfirmation(std::uint64_t serial, const ConfirmTarget& t, const std::string& id, int polls_left) {
    if (hosted.serial != serial || !hosted.done) return;
    if (polls_left <= 0) return EndHosted(serial, E(kRpcTransactionRejected, "Confirmation timed out"));
    std::string path;
    switch (t.kind) {
      case ConfirmTarget::kTransaction: path = "/guardian/v1/transactions/" + PercentEncode(id) + "?chainType=evm&chainID=" + PercentEncode(t.chain); break;
      case ConfirmTarget::kErc191: path = "/guardian/v1/erc191-messages/" + PercentEncode(id); break;
      case ConfirmTarget::kEip712: path = "/guardian/v1/messages/" + PercentEncode(id); break;
    }
    WithUser(G([this, serial, t, id, polls_left, path](RpcError e, User u) {
      auto again = [this, serial, t, id, polls_left]() {
        d.scheduler->After(cfg.confirmation_poll_interval_seconds, G([this, serial, t, id, polls_left] { PollConfirmation(serial, t, id, polls_left - 1); }));
      };
      if (e.code == kRpcUnauthorized) return EndHosted(serial, e);
      if (e.code != 0) return again();  // transient (offline, refresh failed): keep waiting until the timeout
      Send("GET", cfg.api_url + path, {{"Authorization", "Bearer " + u.access_token}}, "", G([this, serial, again](HttpJson j) {
             if (hosted.serial != serial || !hosted.done) return;
             if (j.net.code != 0 || j.status >= 500 || j.status == 429) return again();
             if (j.status < 200 || j.status >= 300)
               return EndHosted(serial, E(kRpcInternalError, "Confirmation status failed: " + HttpFail("Guardian", j).message));
             // The guardian knows only `pending` and `confirmed`; there is no server-side rejection, so declining
             // shows up as a timeout or a CancelPendingConfirmation.
             if (j.parsed && StrOr(j.body.Find("status")) == "confirmed") return EndHosted(serial, RpcError{});
             again();
           }));
    }));
  }

  void CancelHosted() {
    if (hosted.done) EndHosted(hosted.serial, E(kRpcTransactionRejected, "The user declined the confirmation"));
  }

  // ---------------------------------------------------------------- transactions

  // Wallet nonce in `space`, packed as the contract expects. An undeployed wallet has nonce 0.
  void ReadNonce(const std::string& wallet_text, const U256& space, std::function<void(RpcError, U256)> cb) {
    const Hash32 sel = Keccak256(std::string("readNonce(uint256)"));
    Bytes data(sel.begin(), sel.begin() + 4);
    data.insert(data.end(), space.be.begin(), space.be.end());
    Value call = Value::MakeObject();
    call.Set("to", wallet_text);
    call.Set("data", ToHex0x(data));
    Value params = Value::MakeArray();
    params.Push(call);
    params.Push("latest");
    JsonRpc(cfg.rpc_url, {}, "eth_call", params, "RPC", G([space, cb](RpcResult r) {
              U256 n;
              if (!r.ok()) {
                if (r.error.message.find("execution reverted") == std::string::npos) return cb(r.error, U256{});
              } else {
                const std::string* s = r.result.AsString();
                if (!s) return cb(E(kRpcInternalError, "unexpected nonce response"), U256{});
                if (!s->empty() && *s != "0x" && !U256::FromHex(*s, &n)) return cb(E(kRpcInternalError, "unexpected nonce response"), U256{});
              }
              U256 packed;
              if (!EncodeNonce(space, n, &packed)) return cb(E(kRpcInternalError, "nonce overflow"), U256{});
              cb(RpcError{}, packed);
            }));
  }

  struct Fee {
    U256 price;
    std::string recipient_text;
    Address recipient{};
  };

  void GetFee(const std::string& wallet_text, const MetaTx& tx, const U256& chain, std::function<void(RpcError, Fee)> cb) {
    Value item = Value::MakeObject();
    item.Set("userAddress", wallet_text);
    item.Set("data", ToHex0x(EncodeMetaTxArray({tx})));
    item.Set("chainId", Eip155(chain));
    Value params = Value::MakeArray();
    params.Push(item);
    Relayer("im_getFeeOptions", params, G([this, cb](RpcResult r) {
              if (!r.ok()) return cb(r.error, Fee{});
              const Value::Array* opts = r.result.AsArray();
              if (!opts) return cb(E(kRpcInternalError, "Invalid fee options received from relayer"), Fee{});
              for (const Value& o : *opts) {
                if (StrOr(o.Find("tokenSymbol")) != cfg.fee_token_symbol) continue;
                Fee f;
                f.recipient_text = StrOr(o.Find("recipientAddress"));
                const Value* price = o.Find("tokenPrice");
                std::string err;
                if (!price || !ParseUint256(*price, &f.price, &err) || !ParseAddress(f.recipient_text, &f.recipient))
                  return cb(E(kRpcInternalError, "Invalid fee option received from relayer"), Fee{});
                U256 cap;
                if (!cfg.max_fee_wei.empty() && U256::FromDecimal(cfg.max_fee_wei, &cap) &&
                    std::lexicographical_compare(cap.be.begin(), cap.be.end(), f.price.be.begin(), f.price.be.end()))
                  return cb(E(kRpcInternalError, "The relayer's fee " + f.price.ToDecimal() + " is above max_fee_wei " + cfg.max_fee_wei), Fee{});
                return cb(RpcError{}, std::move(f));
              }
              cb(E(kRpcInternalError, "Failed to retrieve fees for " + cfg.fee_token_symbol + " token"), Fee{});
            }));
  }

  static Value GuardianTxBody(const U256& chain, const U256& nonce, const std::string& user_address, const std::vector<Planned>& txs) {
    Value metas = Value::MakeArray();
    for (const Planned& p : txs) {
      Value m = Value::MakeObject();
      m.Set("delegateCall", p.tx.delegate_call);
      m.Set("revertOnError", p.tx.revert_on_error);
      m.Set("gasLimit", p.tx.gas_limit.ToDecimal());
      m.Set("target", p.to_text);
      m.Set("value", p.tx.value.ToDecimal());
      m.Set("data", p.data_text);
      metas.Push(std::move(m));
    }
    Value data = Value::MakeObject();
    data.Set("nonce", nonce.ToDecimal());
    data.Set("userAddress", user_address);
    data.Set("metaTransactions", std::move(metas));
    Value body = Value::MakeObject();
    body.Set("chainType", "evm");
    body.Set("chainId", Eip155(chain));
    body.Set("transactionData", std::move(data));
    return body;
  }

  static bool ParseTxRequest(const Value& req, Planned* out, RpcError* err) {
    const std::string to = StrOr(req.Find("to"));
    if (!req.IsObject() || to.empty()) {
      *err = E(kRpcInvalidParams, "eth_sendTransaction requires a \"to\" field");
      return false;
    }
    Planned p;
    p.to_text = to;
    p.tx.revert_on_error = true;
    if (!ParseAddress(to, &p.tx.target)) {
      *err = E(kRpcInvalidParams, "invalid \"to\" address");
      return false;
    }
    const Value* data = req.Find("data");
    if (data && !data->IsNull()) {
      const std::string* s = data->AsString();
      if (!s || (!s->empty() && !IsHexString(*s)) || !ParseHex(*s, &p.tx.data)) {
        *err = E(kRpcInvalidParams, "\"data\" must be 0x-prefixed hex bytes");
        return false;
      }
      if (!s->empty()) p.data_text = *s;
    }
    const Value* value = req.Find("value");
    if (value && !value->IsNull()) {
      std::string why;
      if (!ParseUint256(*value, &p.tx.value, &why)) {
        *err = E(kRpcInvalidParams, "invalid \"value\": " + why);
        return false;
      }
    }
    *out = std::move(p);
    return true;
  }

  // ---------------------------------------------------------------- flows
  //
  // A flow is a list of steps run in order; the first error ends it. Steps share a context struct and each starts
  // one async call, so a flow reads top to bottom instead of nesting a callback per call.

  using Next = std::function<void(RpcError)>;
  using Step = std::function<void(Next)>;

  static void RunFrom(std::shared_ptr<std::vector<Step>> steps, std::size_t i, Next done) {
    if (i == steps->size()) return done(RpcError{});
    (*steps)[i]([steps, i, done](RpcError e) {
      if (e.code != 0) return done(e);
      RunFrom(steps, i + 1, done);
    });
  }
  static void Flow(std::vector<Step> steps, Next done) {
    RunFrom(std::make_shared<std::vector<Step>>(std::move(steps)), 0, std::move(done));
  }

  // Callback for an async call that yields a value: stores it in *slot and moves on, or ends the flow on error.
  template <class T>
  static std::function<void(RpcError, T)> Store(T* slot, Next next) {
    return [slot, next](RpcError e, T v) {
      if (e.code != 0) return next(e);
      *slot = std::move(v);
      next(RpcError{});
    };
  }

  // Relayer call whose result is consumed by `use`, which returns the error (if any) to end the flow with.
  void RelayerThen(const std::string& method, Value params, std::function<RpcError(const Value&)> use, Next next) {
    Relayer(method, std::move(params), [use, next](RpcResult r) { next(r.ok() ? use(r.result) : r.error); });
  }

  struct Ctx {  // everything the flows share; each flow uses the fields it needs
    User user;
    Address wallet{}, owner{}, signer{};
    std::string from, payload, relayer_id, hash, relayer_sig, deploy_id, name, address;
    U256 chain, space, nonce;
    Fee fee;
    std::vector<Planned> txs;
    Value request, typed, out;
    Bytes sig;
    Hash32 digest{};
    std::string guardian_path, relayer_method, summary;
    bool erc191 = false;
    Value guardian_body, relayer_params;
  };
  using CtxP = std::shared_ptr<Ctx>;

  Step WalletUserStep(CtxP c) {
    return [this, c](Next n) {
      WithWalletUser([c, n](RpcError e, User u, Address w) {
        if (e.code != 0) return n(e);
        c->user = std::move(u);
        c->wallet = w;
        n(RpcError{});
      });
    };
  }
  Step ChainStep(CtxP c) {
    return [this, c](Next n) { WithChain(Store(&c->chain, n)); };
  }

  // ---------------------------------------------------------------- transactions: build, guardian, sign, submit

  static std::vector<MetaTx> Metas(const Ctx& c) {
    std::vector<MetaTx> v;
    for (const Planned& p : c.txs) v.push_back(p.tx);
    return v;
  }

  static std::string TxSummary(const std::vector<Planned>& txs) {
    std::string out;
    for (const Planned& p : txs) {
      out += "To: " + p.to_text + "\nValue (wei): " + p.tx.value.ToDecimal() + "\nData: " + (p.data_text.size() > 200 ? Preview(p.data_text) : p.data_text) + "\n\n";
    }
    return out;
  }

  // Calls back with the relayer's id for the submitted transaction.
  void PrepareAndSubmit(const Address& wallet, const std::string& wallet_text, const Value& request, const U256& space,
                        std::function<void(RpcError, std::string)> done) {
    Planned main;
    RpcError perr;
    if (!ParseTxRequest(request, &main, &perr)) return done(perr, "");
    auto c = std::make_shared<Ctx>();
    c->wallet = wallet;
    c->from = wallet_text;
    c->space = space;
    c->txs.push_back(std::move(main));
    Flow(
        {
            [this, c](Next n) { WithChain(Store(&c->chain, n)); },
            [this, c](Next n) { ReadNonce(c->from, c->space, Store(&c->nonce, n)); },
            [this, c](Next n) { GetFee(c->from, c->txs[0].tx, c->chain, Store(&c->fee, n)); },
            [c](Next n) {
              if (!c->fee.price.IsZero()) {
                Planned f;
                f.tx.revert_on_error = true;
                f.tx.target = c->fee.recipient;
                f.tx.value = c->fee.price;
                f.to_text = c->fee.recipient_text;
                c->txs.push_back(std::move(f));
              }
              n(RpcError{});
            },
            // Guardian first, so nothing is signed that the guardian would refuse.
            [this, c](Next n) { Guardian("/guardian/v1/transactions/evm/evaluate", GuardianTxBody(c->chain, c->nonce, c->from, c->txs),
                                              ConfirmTarget{ConfirmTarget::kTransaction, c->from, Eip155(c->chain)}, TxSummary(c->txs), n); },
            [this, c](Next n) {
              const Hash32 hash = SubDigestHash(c->chain, c->wallet, DigestOfTxsAndNonce(c->nonce, Metas(*c)));
              TeeSignHash(hash, [c, n](RpcError e, Bytes sig, Address) {
                if (e.code != 0) return n(e);
                c->sig = std::move(sig);
                n(RpcError{});
              });
            },
            [this, c](Next n) {
              Value item = Value::MakeObject();
              item.Set("to", c->from);
              item.Set("data", ToHex0x(EncodeExecuteCall(Metas(*c), c->nonce, EncodeOwnerSignature(c->sig))));
              item.Set("chainId", Eip155(c->chain));
              Value params = Value::MakeArray();
              params.Push(item);
              RelayerThen("eth_sendTransaction", params, [c](const Value& v) -> RpcError {
                const std::string* id = v.AsString();
                if (!id || id->empty()) return E(kRpcInternalError, "Relayer returned no transaction id");
                c->relayer_id = *id;
                return RpcError{};
              }, n);
            },
        },
        [c, done](RpcError e) { done(e, e.code ? std::string() : c->relayer_id); });
  }

  // The relayer only knows the on-chain hash once it has submitted the transaction, so poll until it leaves PENDING.
  // Transient failures are retried like in the TS SDK; a signed-out user is not.
  void PollRelayer(const std::string& relayer_id, int retries_left, std::function<void(RpcError, std::string)> cb) {
    Value params = Value::MakeArray();
    params.Push(relayer_id);
    Relayer("im_getTransactionByHash", params, G([this, relayer_id, retries_left, cb](RpcResult r) {
              if (!r.ok() && r.error.code == kRpcUnauthorized) return cb(r.error, "");
              if (r.ok() && r.result.IsObject()) {
                const std::string status = StrOr(r.result.Find("status"));
                if (status == "SUBMITTED" || status == "SUCCESSFUL") {
                  const std::string hash = StrOr(r.result.Find("hash"));
                  if (hash.empty()) return cb(E(kRpcInternalError, "Relayer returned no transaction hash"), "");
                  return cb(RpcError{}, hash);
                }
                if (!status.empty() && status != "PENDING") {
                  std::string msg = "Transaction failed to submit with status " + status + ".";
                  const std::string detail = StrOr(r.result.Find("statusMessage"));
                  if (!detail.empty()) msg += " Error message: " + detail;
                  return cb(E(kRpcServerError, msg), "");
                }
              }
              if (retries_left <= 0) return cb(E(kRpcServerError, "transaction hash not generated in time"), "");
              d.scheduler->After(cfg.relayer_poll_interval_seconds, G([this, relayer_id, retries_left, cb] { PollRelayer(relayer_id, retries_left - 1, cb); }));
            }));
  }

  void SendTransaction(const Value::Array& params, Done done) {
    auto c = std::make_shared<Ctx>();
    c->request = params.empty() ? Value() : params[0];
    Flow(
        {
            WalletUserStep(c),
            [this, c](Next n) { PrepareAndSubmit(c->wallet, c->user.zkevm_eth_address, c->request, U256{}, Store(&c->relayer_id, n)); },
            [this, c](Next n) { PollRelayer(c->relayer_id, cfg.relayer_poll_retries, Store(&c->hash, n)); },
        },
        [c, done](RpcError e) { done(e.code ? Fail(e) : Ok(Value(c->hash))); });
  }

  // ---------------------------------------------------------------- message signing

  // guardian -> relayer co-signature -> TEE signature over the sub-digest -> packed. The caller fills
  // guardian_path/body, relayer_method/params, digest and chain first.
  void AppendSignSteps(std::vector<Step>* steps, CtxP c) {
    steps->push_back([this, c](Next n) { Guardian(c->guardian_path, c->guardian_body, ConfirmTarget{c->erc191 ? ConfirmTarget::kErc191 : ConfirmTarget::kEip712, c->from, Eip155(c->chain)}, c->summary, n); });
    steps->push_back([this, c](Next n) {
      RelayerThen(c->relayer_method, c->relayer_params, [c](const Value& v) -> RpcError {
        const std::string* s = v.AsString();
        if (!s) return E(kRpcInternalError, "Relayer returned no signature");
        c->relayer_sig = *s;
        return RpcError{};
      }, n);
    });
    steps->push_back([this, c](Next n) {
      TeeSignHash(SubDigestHash(c->chain, c->wallet, c->digest), [c, n](RpcError e, Bytes sig, Address signer) {
        if (e.code != 0) return n(e);
        c->sig = std::move(sig);
        c->signer = signer;
        n(RpcError{});
      });
    });
    steps->push_back([c](Next n) {
      Bytes packed;
      std::string why;
      if (!PackSignatures(c->sig, c->signer, c->relayer_sig, &packed, &why))
        return n(E(kRpcInternalError, "could not combine signatures: " + why));
      c->out = Value(ToHex0x(packed));
      n(RpcError{});
    });
  }

  static Step RequireFromIsWallet(CtxP c, const char* message) {
    return [c, message](Next n) {
      Address a{};
      if (!ParseAddress(c->from, &a) || a != c->wallet) return n(E(kRpcInvalidParams, message));
      n(RpcError{});
    };
  }

  void PersonalSign(const Value::Array& params, Done done) {
    const std::string message = params.size() > 0 ? StrOr(&params[0]) : "";
    const std::string from = params.size() > 1 ? StrOr(&params[1]) : "";
    if (from.empty() || message.empty()) return done(Err(kRpcInvalidParams, "personal_sign requires an address and a message"));
    auto c = std::make_shared<Ctx>();
    c->from = from;
    const bool deploy_first = cfg.force_scw_deploy_before_message_signature;

    std::vector<Step> steps;
    steps.push_back(WalletUserStep(c));
    steps.push_back(RequireFromIsWallet(c, "personal_sign requires the signer to be the from address"));
    steps.push_back([c, message](Next n) {
      if (!MessageToPayload(message, &c->payload)) return n(E(kRpcInvalidParams, "personal_sign message is not valid UTF-8 text"));
      n(RpcError{});
    });
    steps.push_back(ChainStep(c));
    if (deploy_first) {
      // An undeployed wallet (nonce 0) gets a no-op transaction first; we wait for it after signing.
      steps.push_back([this, c](Next n) { ReadNonce(c->user.zkevm_eth_address, U256{}, Store(&c->nonce, n)); });
      steps.push_back([this, c](Next n) {
        if (!c->nonce.IsZero()) return n(RpcError{});
        Value deploy = Value::MakeObject();
        deploy.Set("to", c->user.zkevm_eth_address);
        deploy.Set("value", "0");
        PrepareAndSubmit(c->wallet, c->user.zkevm_eth_address, deploy, U256{}, Store(&c->deploy_id, n));
      });
    }
    steps.push_back([c](Next n) {
      c->digest = HashPersonalMessage(c->payload);
      c->summary = c->payload;
      c->erc191 = true;
      c->guardian_path = "/guardian/v1/erc191-messages/evaluate";
      c->guardian_body = Value::MakeObject();
      c->guardian_body.Set("chainID", Eip155(c->chain));
      c->guardian_body.Set("payload", c->payload);
      c->relayer_method = "im_sign";
      Value item = Value::MakeObject();
      item.Set("chainId", Eip155(c->chain));
      item.Set("address", c->from);
      item.Set("message", c->payload);
      c->relayer_params = Value::MakeArray();
      c->relayer_params.Push(item);
      n(RpcError{});
    });
    AppendSignSteps(&steps, c);
    if (deploy_first) {
      steps.push_back([this, c](Next n) {
        if (c->deploy_id.empty()) return n(RpcError{});
        PollRelayer(c->deploy_id, cfg.relayer_poll_retries, [n](RpcError e, std::string) { n(e); });
      });
    }
    Flow(std::move(steps), [c, done](RpcError e) { done(e.code ? Fail(e) : Ok(c->out)); });
  }

  // Accepts the typed data as a JSON string or object and pins domain.chainId to the connected chain.
  static bool NormalizeTypedData(const Value& in, const U256& chain, Value* out, RpcError* err) {
    Value td;
    if (const std::string* s = in.AsString()) {
      if (!Value::Parse(*s, &td)) {
        *err = E(kRpcInvalidParams, "Failed to parse typed data JSON");
        return false;
      }
    } else if (in.IsObject()) {
      td = in;
    } else {
      *err = E(kRpcInvalidParams, "Invalid typed data argument");
      return false;
    }
    for (const char* k : {"types", "domain", "primaryType", "message"}) {
      if (!td.IsObject() || !td.Find(k)) {
        *err = E(kRpcInvalidParams, "Invalid typed data argument. The following properties are required: types, domain, primaryType, message");
        return false;
      }
    }
    const Value* domain = td.Find("domain");
    if (!domain->IsObject()) {
      *err = E(kRpcInvalidParams, "Invalid typed data argument: domain must be an object");
      return false;
    }
    if (const Value* cid = domain->Find("chainId")) {
      bool present = true;
      U256 given;
      std::string why;
      if (const std::int64_t* i = cid->AsInt()) present = *i != 0;
      else if (const std::string* s = cid->AsString()) present = !s->empty();
      else if (const double* dbl = cid->AsDouble()) present = *dbl != 0;
      else present = !cid->IsNull();
      if (present) {
        if (!ParseUint256(*cid, &given, &why) || given != chain) {
          *err = E(kRpcInvalidParams, "Invalid chainId, expected " + chain.ToDecimal());
          return false;
        }
        if (!chain.FitsUint(63)) {
          *err = E(kRpcInvalidParams, "unsupported chain id");
          return false;
        }
        std::int64_t chain_number = 0;
        for (int i = 24; i < 32; ++i) chain_number = chain_number * 256 + chain.be[i];
        Value fixed = *domain;
        fixed.Set("chainId", Value(chain_number));
        td.Set("domain", std::move(fixed));
      }
    }
    *out = std::move(td);
    return true;
  }

  void SignTypedData(const std::string& method, const Value::Array& params, Done done) {
    const std::string from = params.size() > 0 ? StrOr(&params[0]) : "";
    if (from.empty() || params.size() < 2 || params[1].IsNull() || (params[1].AsString() && params[1].AsString()->empty()))
      return done(Err(kRpcInvalidParams, method + " requires an address and a typed data JSON"));
    auto c = std::make_shared<Ctx>();
    c->from = from;
    const Value typed_in = params[1];

    std::vector<Step> steps;
    steps.push_back(WalletUserStep(c));
    // The TS SDK does not check this; a signature for another address's wallet is useless, so refuse it.
    steps.push_back(RequireFromIsWallet(c, "the signer must be the connected wallet address"));
    steps.push_back(ChainStep(c));
    steps.push_back([c, typed_in](Next n) {
      RpcError nerr;
      if (!NormalizeTypedData(typed_in, c->chain, &c->typed, &nerr)) return n(nerr);
      std::string why;
      if (!HashTypedData(c->typed, &c->digest, &why)) return n(E(kRpcInvalidParams, "Invalid typed data: " + why));
      c->summary = c->typed.ToJson();
      c->guardian_path = "/guardian/v1/messages/evaluate";
      c->guardian_body = Value::MakeObject();
      c->guardian_body.Set("chainID", c->chain.ToDecimal());  // decimal here, unlike personal_sign's eip155 form
      c->guardian_body.Set("payload", c->typed);
      c->relayer_method = "im_signTypedData";
      Value item = Value::MakeObject();
      item.Set("address", c->from);
      item.Set("eip712Payload", c->typed);
      item.Set("chainId", Eip155(c->chain));
      c->relayer_params = Value::MakeArray();
      c->relayer_params.Push(item);
      n(RpcError{});
    });
    AppendSignSteps(&steps, c);
    Flow(std::move(steps), [c, done](RpcError e) { done(e.code ? Fail(e) : Ok(c->out)); });
  }

  // ---------------------------------------------------------------- registration

  void RequestAccounts(Done done) {
    WithUser(G([this, done](RpcError e, User u) {
      if (e.code != 0) return done(Fail(e));
      if (u.has_zkevm) return done(Ok(AddressList(u.zkevm_eth_address)));
      Register(u, done);
    }));
  }

  static Value AddressList(const std::string& a) {
    Value v = Value::MakeArray();
    v.Push(a);
    return v;
  }

  // Creates the user's counterfactual smart-contract wallet: prove control of the owner key by signing a fixed
  // message, then ask the Passport API to derive and record the wallet.
  void Register(const User& user, Done done) {
    auto c = std::make_shared<Ctx>();
    c->user = user;
    Flow(
        {
            [this, c](Next n) { EnsureTee(c->user, Store(&c->owner, n)); },
            [this, c](Next n) {
              TeeSignText(kRegisterMessage, [c, n](RpcError e, Bytes sig, Address) {
                if (e.code != 0) return n(e);
                if (sig[64] >= 27) sig[64] = static_cast<std::uint8_t>(sig[64] - 27);  // the Passport API wants v as 0 or 1
                c->sig = std::move(sig);
                n(RpcError{});
              });
            },
            ChainStep(c),
            [this, c](Next n) {
              Send("GET", cfg.api_url + "/v1/chains", {}, "", [c, n](HttpJson j) {
                if (j.failed()) return n(HttpFail("Failed to list chains", j));
                const Value* result = j.parsed ? j.body.Find("result") : nullptr;
                if (const Value::Array* chains = result ? result->AsArray() : nullptr) {
                  for (const Value& ch : *chains)
                    if (StrOr(ch.Find("id")) == Eip155(c->chain)) c->name = StrOr(ch.Find("name"));
                }
                if (c->name.empty()) return n(E(kRpcInternalError, "Chain name does not exist on for chain id " + c->chain.ToDecimal()));
                n(RpcError{});
              });
            },
            [this, c](Next n) {
              WithUser([this, c, n](RpcError e, User fresh) {
                if (e.code != 0) return n(e);
                Value body = Value::MakeObject();
                body.Set("ethereum_address", ToChecksumAddress(c->owner));
                body.Set("ethereum_signature", ToHex0x(c->sig));
                Send("POST", cfg.api_url + "/v2/chains/" + PercentEncode(c->name) + "/passport/counterfactual-address",
                     Json({{"Authorization", "Bearer " + fresh.access_token}}), body.ToJson(), [c, n](HttpJson r) {
                       if (r.failed()) return n(E(kRpcInternalError, "Failed to create counterfactual address: " + HttpFail("Passport API", r).message));
                       c->address = r.parsed ? StrOr(r.body.Find("counterfactual_address")) : "";
                       Address parsed;
                       if (!ParseAddress(c->address, &parsed)) return n(E(kRpcInternalError, "Failed to create counterfactual address: invalid response"));
                       n(RpcError{});
                     });
              });
            },
            // Pick up the wallet claims the server just added to this user's tokens.
            [this](Next n) { d.auth->RefreshUser(G([n](UserResult) { n(RpcError{}); })); },
        },
        [c, done](RpcError e) { done(e.code ? Fail(e) : Ok(AddressList(c->address))); });
  }

  // ---------------------------------------------------------------- dispatch

  void Passthrough(const std::string& method, Value params, Done done) {
    JsonRpc(cfg.rpc_url, {}, method, std::move(params), "RPC", std::move(done));
  }

  // [first, block-or-latest]
  static Value WithBlock(const Value::Array& p, std::size_t block_index) {
    Value v = Value::MakeArray();
    for (std::size_t i = 0; i < block_index; ++i) v.Push(i < p.size() ? p[i] : Value());
    v.Push(p.size() > block_index && !p[block_index].IsNull() ? p[block_index] : Value("latest"));
    return v;
  }

  // ---------------------------------------------------------------- linked wallets (Passport profile API)

  static std::string ApiErrorText(const HttpJson& j) {
    if (j.net.code != 0) return j.net.message;
    if (j.parsed && j.body.IsObject()) {
      const std::string code = StrOr(j.body.Find("code")), msg = StrOr(j.body.Find("message"));
      if (!msg.empty()) return code.empty() ? msg : code + ": " + msg;
    }
    return "HTTP error " + std::to_string(j.status);
  }

  // GET /passport-profile/v1/user/info -> linked_addresses. The TS SDK returns [] when nobody is signed in; here it is
  // an error, so "no linked wallets" and "not signed in" cannot be confused.
  void GetLinkedAddresses(Done done) {
    WithUser([this, done](RpcError e, User u) {
      if (e.code != 0) return done(Fail(e));
      Send("GET", cfg.api_url + "/passport-profile/v1/user/info", {{"Authorization", "Bearer " + u.access_token}}, "",
           [done](HttpJson j) {
             if (j.failed()) return done(Err(kRpcInternalError, "could not get linked addresses: " + ApiErrorText(j)));
             const Value* list = j.parsed ? j.body.Find("linked_addresses") : nullptr;
             if (!list || !list->IsArray()) return done(Err(kRpcInternalError, "the profile response had no linked_addresses"));
             done(Ok(*list));
           });
    });
  }

  // POST /passport-profile/v2/linked-wallets. The caller supplies the external wallet's EIP-712 signature and nonce;
  // this SDK never holds that wallet's key. Params: [{type, walletAddress, signature, nonce}].
  void LinkExternalWallet(const Value::Array& p, Done done) {
    if (p.empty() || !p[0].IsObject()) return done(Err(kRpcInvalidParams, "expected [{type, walletAddress, signature, nonce}]"));
    const std::string type = StrOr(p[0].Find("type")), address = StrOr(p[0].Find("walletAddress")),
                      signature = StrOr(p[0].Find("signature")), nonce = StrOr(p[0].Find("nonce"));
    Address a{};
    if (type.empty() || type.size() > 32 || type == "Passport" || type == "com.immutable.passport")
      return done(Err(kRpcInvalidParams, "type must be 1 to 32 characters and not Passport (use the wallet's EIP-6963 rdns, \"External\" or \"WalletConnect\")"));
    if (!ParseAddress(address, &a)) return done(Err(kRpcInvalidParams, "walletAddress is not a valid address"));
    if (signature.empty() || nonce.empty()) return done(Err(kRpcInvalidParams, "signature and nonce are required"));
    WithUser([this, type, address, signature, nonce, done](RpcError e, User u) {
      if (e.code != 0) return done(Fail(e));
      if (!u.has_zkevm) return done(Err(kRpcUnauthorized, "User has not been registered on Immutable zkEVM"));
      Value body = Value::MakeObject();
      body.Set("type", type).Set("wallet_address", address).Set("signature", signature).Set("nonce", nonce);
      Send("POST", cfg.api_url + "/passport-profile/v2/linked-wallets",
           Json({{"Authorization", "Bearer " + u.access_token}}), body.ToJson(), [done](HttpJson j) {
             if (j.failed()) return done(Err(kRpcInternalError, "link wallet failed: " + ApiErrorText(j)));
             done(Ok(j.parsed ? j.body : Value()));
           });
    });
  }

  void Request(const std::string& method, const Value& params_in, Done done) {
    if (!config_error.empty()) return done(Err(kRpcInternalError, "invalid wallet configuration: " + config_error));
    static const Value::Array kNone;
    const Value::Array* arr = params_in.AsArray();
    const Value::Array& p = arr ? *arr : kNone;

    if (method == "eth_requestAccounts") return RequestAccounts(std::move(done));
    if (method == "eth_accounts") {
      d.auth->GetUser(G([done](UserResult r) {
        Value list = Value::MakeArray();
        if (r.status.ok() && r.user.has_zkevm) list.Push(r.user.zkevm_eth_address);
        done(Ok(std::move(list)));
      }));
      return;
    }
    if (method == "eth_sendTransaction") return SendTransaction(p, std::move(done));
    if (method == "personal_sign") return PersonalSign(p, std::move(done));
    if (method == "eth_signTypedData" || method == "eth_signTypedData_v4") return SignTypedData(method, p, std::move(done));
    if (method == "eth_chainId") {
      return WithChain([done](RpcError e, U256 c) { done(e.code ? Fail(e) : Ok(Value(c.ToHex()))); });
    }
    if (method == "im_getLinkedAddresses") return GetLinkedAddresses(std::move(done));
    if (method == "im_linkExternalWallet") return LinkExternalWallet(p, std::move(done));
    if (method == "im_addSessionActivity") return done(Ok(Value()));  // not implemented; harmless to skip
    if (method == "eth_getBalance" || method == "eth_getCode" || method == "eth_getTransactionCount")
      return Passthrough(method, WithBlock(p, 1), std::move(done));
    if (method == "eth_getStorageAt") return Passthrough(method, WithBlock(p, 2), std::move(done));
    if (method == "eth_call" || method == "eth_estimateGas") return Passthrough(method, WithBlock(p, 1), std::move(done));
    if (method == "eth_gasPrice" || method == "eth_blockNumber" || method == "eth_getBlockByHash" ||
        method == "eth_getBlockByNumber" || method == "eth_getTransactionByHash" || method == "eth_getTransactionReceipt")
      return Passthrough(method, params_in.IsArray() ? params_in : Value::MakeArray(), std::move(done));
    done(Err(kRpcUnsupportedMethod, "Method not supported"));
  }
};

WalletClient::WalletClient(Deps deps, WalletConfig config) : impl_(std::make_unique<Impl>(deps, std::move(config))) {}
void WalletClient::SetConfirmationHandler(ConfirmationHandler handler) { impl_->confirm = std::move(handler); }
void WalletClient::SetBrowserOpener(BrowserOpener opener) { impl_->open_browser = std::move(opener); }
void WalletClient::CancelPendingConfirmation() { impl_->CancelHosted(); }

WalletClient::~WalletClient() = default;
void WalletClient::Request(const std::string& method, const Value& params, std::function<void(RpcResult)> done) {
  impl_->Request(method, params, std::move(done));
}

}  // namespace imtbl::passport
