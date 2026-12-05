// WalletClient against fake services. Digests and encodings are computed with the Eth functions that
// eth_test.cpp pins to viem, so these tests check that the right bytes go to the right service in the right order.
#include <algorithm>
#include <deque>

#include "ImmutableWalletCore/Eth.h"
#include "ImmutableWalletCore/Wallet.h"
#include "check.h"
#include "fakes.h"

using namespace fakes;

namespace {

constexpr const char* kDomain = "https://auth.example.com";
constexpr const char* kClient = "client1";
constexpr const char* kRedirect = "myapp://callback";
constexpr const char* kWallet = "0x6a1d6E4f5D3B7Ac2C1A0B6F2D5E9F8AB7c3D2e10";
constexpr const char* kOwner = "0x1111111111111111111111111111111111111111";
constexpr const char* kTarget = "0xA0b86991c6218b36c1d19D4a2e9Eb0cE3606eB48";
constexpr const char* kFeeRecipient = "0x2222222222222222222222222222222222222222";
constexpr std::int64_t kChain = 13473;

struct FakeScheduler : IScheduler {
  std::deque<std::function<void()>> queue;
  std::vector<double> delays;
  void After(double seconds, std::function<void()> fn) override {
    delays.push_back(seconds);
    queue.push_back(std::move(fn));
  }
  void RunNext() {
    auto f = std::move(queue.front());
    queue.pop_front();
    f();
  }
};

Bytes FixedSig() {  // what the fake TEE returns: r = 0x11.., s = 0x22.., v = 27
  Bytes b(65, 0x11);
  for (int i = 32; i < 64; ++i) b[i] = 0x22;
  b[64] = 27;
  return b;
}

Bytes Hex(const std::string& s) {
  Bytes b;
  CHECK_TRUE(imtbl::passport::ParseHex(s, &b));
  return b;
}
Address Addr(const std::string& s) {
  Address a{};
  CHECK_TRUE(ParseAddress(s, &a));
  return a;
}
Value Arr(std::initializer_list<Value> items) {
  Value a = Value::MakeArray();
  for (const Value& v : items) a.Push(v);
  return a;
}
HttpResponse Resp(int status, const std::string& body) {
  HttpResponse r;
  r.status = status;
  r.body = body;
  return r;
}
std::string RpcOk(const Value& result) {
  Value v = Value::MakeObject();
  v.Set("jsonrpc", "2.0").Set("id", 1).Set("result", result);
  return v.ToJson();
}
std::string RpcErr(int code, const std::string& msg) {
  Value e = Value::MakeObject();
  e.Set("code", code).Set("message", msg);
  Value v = Value::MakeObject();
  v.Set("jsonrpc", "2.0").Set("id", 1).Set("error", e);
  return v.ToJson();
}

struct WRig {
  FakeClock clock;
  FakeRandom random;
  TestHasher hasher;
  FakeStore store;
  FakeHttp http;
  FakeScheduler sched;
  std::unique_ptr<AuthClient> auth;
  std::unique_ptr<WalletClient> wallet;

  // What the fake services do.
  bool registered = true;             // do ID tokens carry wallet claims?
  std::string nonce_result = "0x0000000000000000000000000000000000000000000000000000000000000005";
  std::string nonce_error;            // JSON-RPC error message for readNonce; empty = none
  std::string fee_price = "250";
  std::string fee_symbol = "IMX";
  int guardian_status = 200;
  std::string guardian_body = "{\"confirmationRequired\":false}";
  std::deque<std::string> confirm_statuses;  // what GET .../transactions|messages/<id> answers, then the last one repeats
  int confirm_http = 200;
  std::deque<std::string> poll_statuses{"SUBMITTED"};
  std::string status_message;
  std::string relayer_sig;
  std::vector<std::string> calls;     // labels in the order the services were hit
  std::vector<HttpRequest> reqs;
  std::vector<std::string> status_urls;
  std::string last_tee_text, last_guardian_body, last_register_body, last_relayer_data;
  Value last_relayer_params, last_im_sign_params;
  int auth_token_calls = 0;
  int link_status = 201;
  std::string link_body = "{\"address\":\"0x00000000000000000000000000000000000000bb\",\"type\":\"io.metamask\"}";
  Value last_link_body;
  std::string last_link_auth;

  WRig() {
    SequenceSigner theirs;  // the relayer's co-signature: a single EOA part
    theirs.weight = 1;
    theirs.signature = Bytes(66, 0x55);
    const Bytes enc = EncodeSequenceSignature(0, {theirs});
    relayer_sig = imtbl::passport::HexEncode(enc.data() + 2, enc.size() - 2);
    http.handler = [this](const HttpRequest& r) { return Handle(r); };
    auth = std::make_unique<AuthClient>(AuthClient::Deps{&clock, &random, &hasher, &store, &http});
    Build(Cfg());
  }

  static WalletConfig Cfg() {
    WalletConfig c;
    c.rpc_url = "https://rpc.example.com";
    c.relayer_url = "https://relayer.example.com";
    c.api_url = "https://api.example.com";
    c.tee_url = "https://tee.example.com";
    c.relayer_poll_retries = 3;
    return c;
  }
  void Build(WalletConfig c) { wallet = std::make_unique<WalletClient>(WalletClient::Deps{&sched, &http, auth.get()}, std::move(c)); }

  Value Claims() const {
    Value c = Value::MakeObject();
    c.Set("iss", std::string(kDomain) + "/").Set("aud", kClient).Set("sub", "auth0|1").Set("email", "a@b.com").Set("exp", clock.now + 3600);
    if (registered) {
      Value p = Value::MakeObject();
      p.Set("zkevm_eth_address", kWallet).Set("zkevm_user_admin_address", kOwner);
      c.Set("passport", p);
    }
    return c;
  }

  static Value Body(const HttpRequest& r) {
    Value v;
    Value::Parse(r.body, &v);
    return v;
  }

  HttpResponse Handle(const HttpRequest& r) {
    reqs.push_back(r);
    const std::string& u = r.url;
    if (u == std::string(kDomain) + "/oauth/revoke") return Resp(200, "");
    if (u == std::string(kDomain) + "/oauth/token") {
      calls.push_back("auth.token");
      ++auth_token_calls;
      Value v = Value::MakeObject();
      v.Set("access_token", "at" + std::to_string(auth_token_calls)).Set("id_token", MakeJwt(Claims()));
      v.Set("refresh_token", "rt" + std::to_string(auth_token_calls)).Set("expires_in", 3600).Set("token_type", "Bearer");
      return Resp(200, v.ToJson());
    }
    if (u == "https://tee.example.com/v1/wallet") {
      calls.push_back("tee.create");
      Value v = Value::MakeObject();
      v.Set("public_address", kOwner);
      return Resp(200, v.ToJson());
    }
    if (u == "https://tee.example.com/v1/wallet/sign/message") {
      // Decode message_base64 (standard alphabet) back to the text that was signed.
      const std::string b64 = *Body(r).Find("message_base64")->AsString();
      std::string text;
      std::uint32_t acc = 0;
      int bits = 0;
      for (char ch : b64) {
        if (ch == '=') break;
        const std::string alpha = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        acc = (acc << 6) | static_cast<std::uint32_t>(alpha.find(ch));
        bits += 6;
        if (bits >= 8) {
          bits -= 8;
          text += static_cast<char>((acc >> bits) & 0xff);
        }
      }
      last_tee_text = text;
      calls.push_back("tee.sign");
      const Bytes sig = FixedSig();
      Value v = Value::MakeObject();
      v.Set("signature", ToHex0x(sig));
      return Resp(200, v.ToJson());
    }
    if (u == "https://api.example.com/passport-profile/v1/user/info") {
      calls.push_back("profile.info");
      return Resp(200, "{\"sub\":\"auth0|1\",\"linked_addresses\":[\"0x00000000000000000000000000000000000000aa\"]}");
    }
    if (u == "https://api.example.com/passport-profile/v2/linked-wallets") {
      calls.push_back("profile.link");
      last_link_body = Body(r);
      last_link_auth = r.headers.empty() ? "" : r.headers[0].second;
      return Resp(link_status, link_body);
    }
    if (u == "https://rpc.example.com") {
      const Value b = Body(r);
      const std::string m = *b.Find("method")->AsString();
      calls.push_back("rpc:" + m);
      if (m == "eth_chainId") return Resp(200, RpcOk(Value("0x34a1")));
      if (m == "eth_call") {
        if (!nonce_error.empty()) return Resp(200, RpcErr(3, nonce_error));
        return Resp(200, RpcOk(Value(nonce_result)));
      }
      return Resp(200, RpcOk(Value("0x10")));
    }
    if (u == "https://relayer.example.com/v1/transactions") {
      const Value b = Body(r);
      const std::string m = *b.Find("method")->AsString();
      calls.push_back("relayer:" + m);
      const Value& params = *b.Find("params");
      if (m == "im_getFeeOptions") {
        Value o = Value::MakeObject();
        o.Set("tokenPrice", fee_price).Set("tokenSymbol", fee_symbol).Set("tokenDecimals", 18);
        o.Set("tokenAddress", "0x0000000000000000000000000000000000000000").Set("recipientAddress", kFeeRecipient);
        return Resp(200, RpcOk(Arr({o})));
      }
      if (m == "eth_sendTransaction") {
        last_relayer_params = params;
        last_relayer_data = *params.AsArray()->at(0).Find("data")->AsString();
        return Resp(200, RpcOk(Value("relayer-id-1")));
      }
      if (m == "im_getTransactionByHash") {
        const std::string status = poll_statuses.front();
        if (poll_statuses.size() > 1) poll_statuses.pop_front();
        Value t = Value::MakeObject();
        t.Set("status", status).Set("hash", "0xfeed").Set("relayerId", "relayer-id-1").Set("chainId", "eip155:13473");
        if (!status_message.empty()) t.Set("statusMessage", status_message);
        return Resp(200, RpcOk(t));
      }
      if (m == "im_sign" || m == "im_signTypedData") {
        last_im_sign_params = params;
        return Resp(200, RpcOk(Value(relayer_sig)));
      }
    }
    if (u.rfind("https://api.example.com/guardian/v1/transactions/t", 0) == 0 || u.rfind("https://api.example.com/guardian/v1/messages/m", 0) == 0 ||
        u.rfind("https://api.example.com/guardian/v1/erc191-messages/m", 0) == 0) {
      calls.push_back("guardian.status");
      status_urls.push_back(u);
      const std::string st = confirm_statuses.size() > 1 ? confirm_statuses.front() : (confirm_statuses.empty() ? "pending" : confirm_statuses.front());
      if (confirm_statuses.size() > 1) confirm_statuses.pop_front();
      return Resp(confirm_http, "{\"status\":\"" + st + "\"}");
    }
    if (u == "https://api.example.com/guardian/v1/transactions/evm/evaluate") {
      calls.push_back("guardian.tx");
      last_guardian_body = r.body;
      return Resp(guardian_status, guardian_body);
    }
    if (u == "https://api.example.com/guardian/v1/erc191-messages/evaluate") {
      calls.push_back("guardian.erc191");
      last_guardian_body = r.body;
      return Resp(guardian_status, guardian_body);
    }
    if (u == "https://api.example.com/guardian/v1/messages/evaluate") {
      calls.push_back("guardian.712");
      last_guardian_body = r.body;
      return Resp(guardian_status, guardian_body);
    }
    if (u == "https://api.example.com/v1/chains") {
      calls.push_back("api.chains");
      return Resp(200, "{\"result\":[{\"id\":\"eip155:1\",\"name\":\"ethereum\"},{\"id\":\"eip155:13473\",\"name\":\"imtbl-zkevm-testnet\"}]}");
    }
    if (u == "https://api.example.com/v2/chains/imtbl-zkevm-testnet/passport/counterfactual-address") {
      calls.push_back("api.register");
      last_register_body = r.body;
      registered = true;  // the next token refresh carries the claims
      Value v = Value::MakeObject();
      v.Set("counterfactual_address", kWallet);
      return Resp(200, v.ToJson());
    }
    return Resp(404, "no such fake route: " + u);
  }

  void Login(bool want_registered = true) {
    registered = want_registered;
    Config c;
    c.client_id = kClient;
    c.authentication_domain = kDomain;
    c.redirect_uri = kRedirect;
    CHECK_TRUE(auth->Init(c).ok());
    std::string url;
    CHECK_TRUE(auth->BeginLogin({}, &url).ok());
    const auto form = ParseForm(url.substr(url.find('?') + 1));
    bool called = false;
    auth->CompleteLogin(std::string(kRedirect) + "?code=abc&state=" + form.at("state"), [&](UserResult r) {
      CHECK_TRUE(r.status.ok());
      called = true;
    });
    CHECK_TRUE(called);
    calls.clear();
    reqs.clear();
  }

  RpcResult Call(const std::string& method, const Value& params) {
    RpcResult out;
    bool called = false;
    wallet->Request(method, params, [&](RpcResult r) {
      out = std::move(r);
      called = true;
    });
    while (!sched.queue.empty()) sched.RunNext();
    CHECK_TRUE(called);
    return out;
  }

  int Index(const std::string& label) const {
    for (std::size_t i = 0; i < calls.size(); ++i)
      if (calls[i] == label) return static_cast<int>(i);
    return -1;
  }
  int Count(const std::string& label) const { return static_cast<int>(std::count(calls.begin(), calls.end(), label)); }

  static Value TxRequest() {
    Value t = Value::MakeObject();
    t.Set("to", kTarget).Set("data", "0xabcdef").Set("value", "7");
    return t;
  }
  static std::vector<MetaTx> ExpectedTxs(bool with_fee) {
    MetaTx main;
    main.revert_on_error = true;
    main.target = Addr(kTarget);
    main.value = U256::FromU64(7);
    main.data = Hex("0xabcdef");
    std::vector<MetaTx> txs{main};
    if (with_fee) {
      MetaTx fee;
      fee.revert_on_error = true;
      fee.target = Addr(kFeeRecipient);
      fee.value = U256::FromU64(250);
      txs.push_back(fee);
    }
    return txs;
  }
};

}  // namespace

TEST(Wallet_send_transaction_signs_and_submits_the_expected_bytes) {
  WRig rig;
  rig.Login();
  rig.poll_statuses = {"PENDING", "PENDING", "SUBMITTED"};
  const RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_TRUE(r.ok());
  CHECK_EQ(*r.result.AsString(), "0xfeed");

  const std::vector<MetaTx> txs = WRig::ExpectedTxs(true);
  const U256 nonce = U256::FromU64(5);
  const Hash32 hash = SubDigestHash(U256::FromU64(kChain), Addr(kWallet), DigestOfTxsAndNonce(nonce, txs));
  CHECK_EQ(rig.last_tee_text, ToHex0x(hash));
  CHECK_EQ(rig.last_relayer_data, ToHex0x(EncodeExecuteCall(txs, nonce, EncodeOwnerSignature(FixedSig()))));
  CHECK_EQ(*rig.last_relayer_params.AsArray()->at(0).Find("to")->AsString(), kWallet);
  CHECK_EQ(*rig.last_relayer_params.AsArray()->at(0).Find("chainId")->AsString(), "eip155:13473");

  // The guardian saw the whole batch, with the nonce in decimal and the fee transaction appended.
  Value g;
  CHECK_TRUE(Value::Parse(rig.last_guardian_body, &g));
  CHECK_EQ(*g.Find("chainType")->AsString(), "evm");
  CHECK_EQ(*g.Find("chainId")->AsString(), "eip155:13473");
  const Value& td = *g.Find("transactionData");
  CHECK_EQ(*td.Find("nonce")->AsString(), "5");
  CHECK_EQ(*td.Find("userAddress")->AsString(), kWallet);
  const Value::Array& metas = *td.Find("metaTransactions")->AsArray();
  CHECK_EQ(metas.size(), 2u);
  CHECK_EQ(*metas[0].Find("target")->AsString(), kTarget);
  CHECK_EQ(*metas[0].Find("value")->AsString(), "7");
  CHECK_EQ(*metas[0].Find("data")->AsString(), "0xabcdef");
  CHECK_EQ(*metas[0].Find("gasLimit")->AsString(), "0");
  CHECK_TRUE(*metas[0].Find("revertOnError")->AsBool());
  CHECK_EQ(*metas[1].Find("target")->AsString(), kFeeRecipient);
  CHECK_EQ(*metas[1].Find("value")->AsString(), "250");
  CHECK_EQ(*metas[1].Find("data")->AsString(), "0x");

  // Guardian before signing, signing before submitting; two PENDING polls waited out on the scheduler.
  CHECK_TRUE(rig.Index("guardian.tx") < rig.Index("tee.sign"));
  CHECK_TRUE(rig.Index("tee.sign") < rig.Index("relayer:eth_sendTransaction"));
  CHECK_EQ(rig.Count("relayer:im_getTransactionByHash"), 3);
  CHECK_EQ(rig.sched.delays.size(), 2u);

  // Tokens: relayer and guardian get the access token, the TEE gets the ID token.
  for (const HttpRequest& q : rig.reqs) {
    auto header = [&](const std::string& k) {
      for (const auto& h : q.headers) if (h.first == k) return h.second;
      return std::string();
    };
    if (q.url.find("tee.example.com") != std::string::npos) {
      CHECK_TRUE(header("Authorization").rfind("Bearer eyJ", 0) == 0);  // a JWT: the ID token
      CHECK_EQ(header("X-Magic-Chain"), "ETH");
      CHECK_EQ(header("X-Magic-API-Key"), "pk_live_10F423798A540ED7");
      CHECK_EQ(header("X-OIDC-Provider-ID"), "aa80b860-8869-4f13-9000-6a6ad3d20017");
    }
    if (q.url.find("relayer.example.com") != std::string::npos || q.url.find("guardian") != std::string::npos)
      CHECK_EQ(header("Authorization"), "Bearer at1");
  }
}

TEST(Wallet_zero_fee_means_no_fee_transaction) {
  WRig rig;
  rig.Login();
  rig.fee_price = "0";
  CHECK_TRUE(rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()})).ok());
  CHECK_EQ(rig.last_relayer_data, ToHex0x(EncodeExecuteCall(WRig::ExpectedTxs(false), U256::FromU64(5), EncodeOwnerSignature(FixedSig()))));
}

static Value LinkParams(const std::string& type = "io.metamask", const std::string& addr = "0x00000000000000000000000000000000000000bb") {
  Value o = Value::MakeObject();
  o.Set("type", type).Set("walletAddress", addr).Set("signature", "0xsig").Set("nonce", "n1");
  return Arr({o});
}

TEST(Wallet_linked_addresses_and_link_external_wallet) {
  WRig rig;
  rig.Login();
  RpcResult r = rig.Call("im_getLinkedAddresses", Value::MakeArray());
  CHECK_TRUE(r.ok());
  CHECK_EQ(r.result.AsArray()->size(), static_cast<std::size_t>(1));

  r = rig.Call("im_linkExternalWallet", LinkParams());
  CHECK_TRUE(r.ok());
  CHECK_EQ(*r.result.Find("type")->AsString(), std::string("io.metamask"));
  CHECK_EQ(*rig.last_link_body.Find("wallet_address")->AsString(), std::string("0x00000000000000000000000000000000000000bb"));
  CHECK_EQ(*rig.last_link_body.Find("nonce")->AsString(), std::string("n1"));
  CHECK_TRUE(rig.last_link_auth.rfind("Bearer ", 0) == 0);

  // Validation happens before any request.
  rig.calls.clear();
  CHECK_EQ(rig.Call("im_linkExternalWallet", LinkParams("Passport")).error.code, static_cast<int>(kRpcInvalidParams));
  CHECK_EQ(rig.Call("im_linkExternalWallet", LinkParams("io.metamask", "0x12")).error.code, static_cast<int>(kRpcInvalidParams));
  CHECK_EQ(rig.Call("im_linkExternalWallet", Value::MakeArray()).error.code, static_cast<int>(kRpcInvalidParams));
  CHECK_EQ(rig.Count("profile.link"), 0);

  // The server's reason is surfaced.
  rig.link_status = 409;
  rig.link_body = "{\"code\":\"ALREADY_LINKED\",\"message\":\"wallet is already linked\"}";
  r = rig.Call("im_linkExternalWallet", LinkParams());
  CHECK_TRUE(!r.ok());
  CHECK_TRUE(r.error.message.find("ALREADY_LINKED") != std::string::npos);

  // No registered Passport wallet: refused before any request.
  WRig unreg;
  unreg.Login(false);
  CHECK_EQ(unreg.Call("im_linkExternalWallet", LinkParams()).error.code, static_cast<int>(kRpcUnauthorized));
  CHECK_EQ(unreg.Count("profile.link"), 0);
}

TEST(Wallet_guardian_refusal_stops_before_signing) {
  WRig rig;
  rig.Login();
  rig.guardian_body = "{\"confirmationRequired\":true,\"transactionId\":\"t1\"}";
  RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_EQ(r.error.code, static_cast<int>(kRpcTransactionRejected));
  CHECK_EQ(rig.Count("tee.sign"), 0);
  CHECK_EQ(rig.Count("relayer:eth_sendTransaction"), 0);

  // A guardian answer that does not say "no confirmation needed" is a refusal too.
  rig.calls.clear();
  rig.guardian_body = "{}";
  r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_EQ(r.error.code, static_cast<int>(kRpcInternalError));
  rig.guardian_body = "not json";
  r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_TRUE(!r.ok());
  CHECK_EQ(rig.Count("tee.sign"), 0);
  CHECK_EQ(rig.Count("relayer:eth_sendTransaction"), 0);
}

TEST(Wallet_confirmation_handler_can_approve_or_decline) {
  WRig rig;
  rig.Login();
  rig.guardian_body = "{\"confirmationRequired\":true}";
  int asked = 0;
  bool answer = true;
  rig.wallet->SetConfirmationHandler([&](const imtbl::passport::ConfirmationRequest& req, std::function<void(bool)> done) {
    ++asked;
    CHECK_TRUE(req.is_transaction);
    CHECK_TRUE(req.summary.find("To: 0x") != std::string::npos);  // the dialog can show what is being signed
    CHECK_TRUE(req.summary.find("Value (wei): ") != std::string::npos);
    done(answer);
    done(!answer);  // a second answer must be ignored
  });
  RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_TRUE(r.ok());
  CHECK_EQ(asked, 1);
  CHECK_EQ(rig.Count("tee.sign"), 1);

  rig.calls.clear();
  answer = false;
  r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_EQ(r.error.code, static_cast<int>(kRpcTransactionRejected));
  CHECK_EQ(rig.Count("tee.sign"), 0);
  CHECK_EQ(rig.Count("relayer:eth_sendTransaction"), 0);

  // Clearing the handler goes back to rejecting.
  rig.wallet->SetConfirmationHandler(nullptr);
  r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_EQ(r.error.code, static_cast<int>(kRpcTransactionRejected));
}

TEST(Wallet_refuses_an_rpc_that_reports_another_chain_than_expected) {
  WRig rig;
  rig.Login();
  WalletConfig bad = WRig::Cfg();
  bad.expected_chain_id = "13371";  // the fake RPC says 13473
  rig.Build(bad);
  RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_EQ(r.error.code, static_cast<int>(kRpcInternalError));
  CHECK_EQ(rig.Count("tee.sign"), 0);
  WalletConfig good = WRig::Cfg();
  good.expected_chain_id = "13473";
  rig.Build(good);
  CHECK_TRUE(rig.Call("eth_chainId", Value::MakeArray()).ok());
  CHECK_EQ(WalletConfig::Mainnet().expected_chain_id, "13371");
  CHECK_EQ(WalletConfig::Testnet().expected_chain_id, "13473");
  WalletConfig junk = WRig::Cfg();
  junk.expected_chain_id = "0x1";
  CHECK_TRUE(!junk.Valid(nullptr));
}

TEST(Wallet_hosted_confirmation_opens_the_passport_page_and_polls_until_confirmed) {
  WRig rig;
  rig.Login();
  WalletConfig cfg = WRig::Cfg();
  cfg.passport_domain = "https://passport.example.com";
  rig.Build(cfg);
  std::vector<std::string> opened;
  rig.wallet->SetBrowserOpener([&](const std::string& url) { opened.push_back(url); return true; });
  bool handler_asked = false;  // the hosted page wins over an in-game handler
  rig.wallet->SetConfirmationHandler([&](const imtbl::passport::ConfirmationRequest&, std::function<void(bool)> done) { handler_asked = true; done(true); });
  rig.guardian_body = "{\"confirmationRequired\":true,\"transactionId\":\"t1\"}";
  rig.confirm_statuses = {"pending", "pending", "confirmed"};
  const RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_TRUE(r.ok());
  CHECK_TRUE(!handler_asked);
  CHECK_EQ(opened.size(), static_cast<std::size_t>(1));
  CHECK_EQ(opened[0], std::string("https://passport.example.com/transaction-confirmation/zkevm/transaction?transactionID=t1&etherAddress=") +
                          kWallet + "&chainType=evm&chainID=eip155%3A13473");
  CHECK_EQ(rig.Count("guardian.status"), 3);
  CHECK_EQ(rig.status_urls[0], "https://api.example.com/guardian/v1/transactions/t1?chainType=evm&chainID=eip155%3A13473");
  CHECK_TRUE(rig.Index("guardian.status") < rig.Index("tee.sign"));  // nothing is signed before the server says confirmed
  for (const auto& q : rig.reqs)
    if (q.url.find("/guardian/v1/transactions/t1") != std::string::npos) CHECK_EQ(q.headers[0].second, "Bearer at1");
}

TEST(Wallet_hosted_confirmation_times_out_cancels_and_reports_a_browser_that_will_not_open) {
  {
    WRig rig;
    rig.Login();
    WalletConfig cfg = WRig::Cfg();
    cfg.passport_domain = "https://passport.example.com";
    cfg.confirmation_timeout_seconds = 4;
    cfg.confirmation_poll_interval_seconds = 2;
    rig.Build(cfg);
    rig.wallet->SetBrowserOpener([&](const std::string&) { return true; });
    rig.guardian_body = "{\"confirmationRequired\":true,\"transactionId\":\"t1\"}";
    rig.confirm_statuses = {"pending"};
    const RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
    CHECK_EQ(r.error.code, static_cast<int>(kRpcTransactionRejected));
    CHECK_EQ(r.error.message, "Confirmation timed out");
    CHECK_EQ(rig.Count("tee.sign"), 0);
  }
  {
    WRig rig;
    rig.Login();
    WalletConfig cfg = WRig::Cfg();
    cfg.passport_domain = "https://passport.example.com";
    rig.Build(cfg);
    rig.wallet->SetBrowserOpener([&](const std::string&) { return true; });
    rig.guardian_body = "{\"confirmationRequired\":true,\"transactionId\":\"t1\"}";
    rig.confirm_statuses = {"pending"};
    RpcResult out;
    bool called = false;
    rig.wallet->Request("eth_sendTransaction", Arr({WRig::TxRequest()}), [&](RpcResult r) { out = std::move(r); called = true; });
    for (int i = 0; i < 2 && !rig.sched.queue.empty(); ++i) rig.sched.RunNext();
    CHECK_TRUE(!called);
    rig.wallet->CancelPendingConfirmation();
    CHECK_TRUE(called);
    CHECK_EQ(out.error.code, static_cast<int>(kRpcTransactionRejected));
    while (!rig.sched.queue.empty()) rig.sched.RunNext();  // a leftover poll does nothing
    CHECK_EQ(rig.Count("tee.sign"), 0);
    rig.wallet->CancelPendingConfirmation();  // nothing waiting: harmless
  }
  {
    WRig rig;
    rig.Login();
    WalletConfig cfg = WRig::Cfg();
    cfg.passport_domain = "https://passport.example.com";
    rig.Build(cfg);
    rig.wallet->SetBrowserOpener([&](const std::string&) { return false; });
    rig.guardian_body = "{\"confirmationRequired\":true,\"transactionId\":\"t1\"}";
    const RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
    CHECK_EQ(r.error.code, static_cast<int>(kRpcInternalError));
    CHECK_EQ(rig.Count("guardian.status"), 0);
  }
  {
    // Hosted is on but the guardian gave no id: fail closed, never ask the in-game handler.
    WRig rig;
    rig.Login();
    WalletConfig cfg = WRig::Cfg();
    cfg.passport_domain = "https://passport.example.com";
    rig.Build(cfg);
    rig.wallet->SetBrowserOpener([&](const std::string&) { return true; });
    bool asked = false;
    rig.wallet->SetConfirmationHandler([&](const ConfirmationRequest&, std::function<void(bool)> answer) { asked = true; answer(true); });
    rig.guardian_body = "{\"confirmationRequired\":true}";
    const RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
    CHECK_EQ(r.error.code, static_cast<int>(kRpcInternalError));
    CHECK_TRUE(!asked);
    CHECK_EQ(rig.Count("tee.sign"), 0);
  }
  CHECK_TRUE(!([] { WalletConfig c = WRig::Cfg(); c.passport_domain = "http://passport.example.com"; return c; }()).Valid(nullptr));
}

TEST(Wallet_hosted_confirmation_for_messages_uses_the_message_page_and_status_endpoint) {
  WRig rig;
  rig.Login();
  WalletConfig cfg = WRig::Cfg();
  cfg.passport_domain = "https://passport.example.com";
  rig.Build(cfg);
  std::string opened;
  rig.wallet->SetBrowserOpener([&](const std::string& url) { opened = url; return true; });
  rig.guardian_body = "{\"confirmationRequired\":true,\"messageId\":\"m1\"}";
  rig.confirm_statuses = {"confirmed"};
  CHECK_TRUE(rig.Call("personal_sign", Arr({Value("hello"), Value(kWallet)})).ok());
  CHECK_EQ(opened, std::string("https://passport.example.com/transaction-confirmation/zkevm/message?messageID=m1&etherAddress=") + kWallet + "&messageType=erc191");
  CHECK_EQ(rig.status_urls[0], "https://api.example.com/guardian/v1/erc191-messages/m1");
}

TEST(Wallet_guardian_http_errors_map_like_the_ts_sdk) {
  WRig rig;
  rig.Login();
  rig.guardian_status = 422;
  rig.guardian_body = "{\"message\":\"insufficient balance\"}";
  RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_EQ(r.error.code, static_cast<int>(kRpcTransactionReverted));
  CHECK_EQ(r.error.message, "Transaction will revert: insufficient balance");
  rig.guardian_status = 403;
  r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_EQ(r.error.message, "Service unavailable");
  rig.guardian_status = 500;
  r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_EQ(r.error.code, static_cast<int>(kRpcInternalError));
  CHECK_EQ(rig.Count("tee.sign"), 0);
}

TEST(Wallet_nonce_handling_for_undeployed_and_broken_rpc) {
  WRig rig;
  rig.Login();
  rig.nonce_result = "0x";  // "returned no data": wallet not deployed
  CHECK_TRUE(rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()})).ok());
  CHECK_EQ(rig.last_relayer_data, ToHex0x(EncodeExecuteCall(WRig::ExpectedTxs(true), U256{}, EncodeOwnerSignature(FixedSig()))));

  rig.nonce_error = "execution reverted";
  CHECK_TRUE(rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()})).ok());

  rig.nonce_error = "rate limited";  // anything else must not be read as "nonce 0"
  rig.calls.clear();
  const RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_TRUE(!r.ok());
  CHECK_EQ(rig.Count("tee.sign"), 0);
}

TEST(Wallet_fee_option_problems_are_reported) {
  WRig rig;
  rig.Login();
  rig.fee_symbol = "USDC";
  const RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_EQ(r.error.message, "Failed to retrieve fees for IMX token");
  CHECK_EQ(rig.Count("guardian.tx"), 0);
}

TEST(Wallet_send_transaction_validates_the_request) {
  WRig rig;
  rig.Login();
  Value no_to = Value::MakeObject();
  no_to.Set("value", "1");
  CHECK_EQ(rig.Call("eth_sendTransaction", Arr({no_to})).error.code, static_cast<int>(kRpcInvalidParams));
  CHECK_EQ(rig.Call("eth_sendTransaction", Arr({})).error.code, static_cast<int>(kRpcInvalidParams));
  Value bad_to = WRig::TxRequest();
  bad_to.Set("to", "0xnothex");
  CHECK_EQ(rig.Call("eth_sendTransaction", Arr({bad_to})).error.code, static_cast<int>(kRpcInvalidParams));
  Value bad_data = WRig::TxRequest();
  bad_data.Set("data", "deadbeef");
  CHECK_EQ(rig.Call("eth_sendTransaction", Arr({bad_data})).error.code, static_cast<int>(kRpcInvalidParams));
  Value bad_value = WRig::TxRequest();
  bad_value.Set("value", "-1");
  CHECK_EQ(rig.Call("eth_sendTransaction", Arr({bad_value})).error.code, static_cast<int>(kRpcInvalidParams));
  CHECK_EQ(rig.Count("tee.sign"), 0);
  // Hex and number values are accepted.
  Value hex_value = WRig::TxRequest();
  hex_value.Set("value", "0x7");
  CHECK_TRUE(rig.Call("eth_sendTransaction", Arr({hex_value})).ok());
}

TEST(Wallet_relayer_polling_outcomes) {
  WRig rig;
  rig.Login();
  rig.poll_statuses = {"PENDING"};  // never leaves PENDING: 1 attempt + 3 retries, then give up
  RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_EQ(r.error.code, static_cast<int>(kRpcServerError));
  CHECK_EQ(r.error.message, "transaction hash not generated in time");
  CHECK_EQ(rig.Count("relayer:im_getTransactionByHash"), 4);

  rig.poll_statuses = {"FAILED"};
  rig.status_message = "out of gas";
  r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_EQ(r.error.message, "Transaction failed to submit with status FAILED. Error message: out of gas");
}

TEST(Wallet_personal_sign) {
  WRig rig;
  rig.Login();
  // "hello" as hex; the zero bytes in front are dropped like the TS SDK does.
  const RpcResult r = rig.Call("personal_sign", Arr({Value("0x000068656c6c6f"), Value(kWallet)}));
  CHECK_TRUE(r.ok());
  Bytes packed;
  std::string why;
  const Hash32 sub = SubDigestHash(U256::FromU64(kChain), Addr(kWallet), HashPersonalMessage("hello"));
  CHECK_EQ(rig.last_tee_text, ToHex0x(sub));
  CHECK_TRUE(PackSignatures(FixedSig(), Addr(kOwner), rig.relayer_sig, &packed, &why));
  CHECK_EQ(*r.result.AsString(), ToHex0x(packed));
  CHECK_TRUE(rig.Index("guardian.erc191") < rig.Index("relayer:im_sign"));
  Value g;
  CHECK_TRUE(Value::Parse(rig.last_guardian_body, &g));
  CHECK_EQ(*g.Find("chainID")->AsString(), "eip155:13473");
  CHECK_EQ(*g.Find("payload")->AsString(), "hello");
  CHECK_EQ(*rig.last_im_sign_params.AsArray()->at(0).Find("message")->AsString(), "hello");

  // Plain text is signed as is.
  CHECK_TRUE(rig.Call("personal_sign", Arr({Value("Only sign this"), Value(kWallet)})).ok());
  CHECK_EQ(rig.last_tee_text, ToHex0x(SubDigestHash(U256::FromU64(kChain), Addr(kWallet), HashPersonalMessage("Only sign this"))));
}

TEST(Wallet_personal_sign_rejections) {
  WRig rig;
  rig.Login();
  CHECK_EQ(rig.Call("personal_sign", Arr({Value("hi")})).error.code, static_cast<int>(kRpcInvalidParams));
  CHECK_EQ(rig.Call("personal_sign", Arr({Value("hi"), Value(kOwner)})).error.code, static_cast<int>(kRpcInvalidParams));
  CHECK_EQ(rig.Call("personal_sign", Arr({Value("0xff"), Value(kWallet)})).error.code, static_cast<int>(kRpcInvalidParams));  // not UTF-8
  CHECK_EQ(rig.Count("tee.sign"), 0);
  rig.guardian_body = "{\"confirmationRequired\":true}";
  CHECK_EQ(rig.Call("personal_sign", Arr({Value("hi"), Value(kWallet)})).error.code, static_cast<int>(kRpcTransactionRejected));
  CHECK_EQ(rig.Count("tee.sign"), 0);
  CHECK_EQ(rig.Count("relayer:im_sign"), 0);
}

TEST(Wallet_personal_sign_can_deploy_the_wallet_first) {
  WRig rig;
  rig.Login();
  WalletConfig cfg = WRig::Cfg();
  cfg.force_scw_deploy_before_message_signature = true;
  rig.Build(cfg);
  rig.nonce_result = "0x";  // undeployed
  const RpcResult r = rig.Call("personal_sign", Arr({Value("hi"), Value(kWallet)}));
  CHECK_TRUE(r.ok());
  CHECK_EQ(rig.Count("relayer:eth_sendTransaction"), 1);  // the deploy transaction
  CHECK_TRUE(rig.Index("relayer:eth_sendTransaction") < rig.Index("relayer:im_sign"));
  CHECK_TRUE(rig.Count("relayer:im_getTransactionByHash") >= 1);

  rig.calls.clear();
  rig.nonce_result = "0x0000000000000000000000000000000000000000000000000000000000000001";  // deployed
  CHECK_TRUE(rig.Call("personal_sign", Arr({Value("hi"), Value(kWallet)})).ok());
  CHECK_EQ(rig.Count("relayer:eth_sendTransaction"), 0);
}

static Value TypedData(const Value& chain_id) {
  Value mail = Value::MakeObject();
  mail.Set("contents", "Hello");
  Value domain = Value::MakeObject();
  domain.Set("name", "Mail").Set("version", "1");
  if (!chain_id.IsNull()) domain.Set("chainId", chain_id);
  domain.Set("verifyingContract", kTarget);
  Value types = Value::MakeObject();
  Value dom_fields = Arr({});
  types.Set("EIP712Domain", dom_fields);
  Value f = Value::MakeObject();
  f.Set("name", "contents").Set("type", "string");
  types.Set("Mail", Arr({f}));
  Value td = Value::MakeObject();
  td.Set("types", types).Set("domain", domain).Set("primaryType", "Mail").Set("message", mail);
  return td;
}

TEST(Wallet_sign_typed_data) {
  WRig rig;
  rig.Login();
  // chainId as a hex string is normalised; the digest must match the numeric form.
  const RpcResult r = rig.Call("eth_signTypedData_v4", Arr({Value(kWallet), Value(TypedData(Value("0x34a1")).ToJson())}));
  CHECK_TRUE(r.ok());
  Hash32 digest;
  std::string why;
  CHECK_TRUE(HashTypedData(TypedData(Value(static_cast<std::int64_t>(kChain))), &digest, &why));
  CHECK_EQ(rig.last_tee_text, ToHex0x(SubDigestHash(U256::FromU64(kChain), Addr(kWallet), digest)));
  Bytes packed;
  CHECK_TRUE(PackSignatures(FixedSig(), Addr(kOwner), rig.relayer_sig, &packed, &why));
  CHECK_EQ(*r.result.AsString(), ToHex0x(packed));
  Value g;
  CHECK_TRUE(Value::Parse(rig.last_guardian_body, &g));
  CHECK_EQ(*g.Find("chainID")->AsString(), "13473");  // decimal here, unlike personal_sign's eip155 form
  CHECK_TRUE(rig.Index("guardian.712") < rig.Index("relayer:im_signTypedData"));
  // Object form works too.
  CHECK_TRUE(rig.Call("eth_signTypedData", Arr({Value(kWallet), TypedData(Value(static_cast<std::int64_t>(kChain)))})).ok());
}

TEST(Wallet_sign_typed_data_rejections) {
  WRig rig;
  rig.Login();
  CHECK_EQ(rig.Call("eth_signTypedData_v4", Arr({Value(kWallet), Value(TypedData(Value("0x1")).ToJson())})).error.code, static_cast<int>(kRpcInvalidParams));  // wrong chain
  CHECK_EQ(rig.Call("eth_signTypedData_v4", Arr({Value(kWallet), Value("{not json")})).error.code, static_cast<int>(kRpcInvalidParams));
  CHECK_EQ(rig.Call("eth_signTypedData_v4", Arr({Value(kWallet), Value("{\"types\":{}}")})).error.code, static_cast<int>(kRpcInvalidParams));
  CHECK_EQ(rig.Call("eth_signTypedData_v4", Arr({Value(kOwner), TypedData(Value())})).error.code, static_cast<int>(kRpcInvalidParams));  // not our wallet
  CHECK_EQ(rig.Call("eth_signTypedData_v4", Arr({Value(kWallet)})).error.code, static_cast<int>(kRpcInvalidParams));
  CHECK_EQ(rig.Count("tee.sign"), 0);
  rig.guardian_body = "{\"confirmationRequired\":true}";
  CHECK_EQ(rig.Call("eth_signTypedData_v4", Arr({Value(kWallet), TypedData(Value())})).error.code, static_cast<int>(kRpcTransactionRejected));
  CHECK_EQ(rig.Count("tee.sign"), 0);
}

TEST(Wallet_registration_creates_the_wallet_and_refreshes_claims) {
  WRig rig;
  rig.Login(false);  // signed in, no wallet yet
  const RpcResult r = rig.Call("eth_requestAccounts", Arr({}));
  CHECK_TRUE(r.ok());
  CHECK_EQ(r.result.AsArray()->size(), 1u);
  CHECK_EQ(*r.result.AsArray()->at(0).AsString(), kWallet);
  CHECK_EQ(rig.last_tee_text, "Only sign this message from Immutable Passport");
  Value body;
  CHECK_TRUE(Value::Parse(rig.last_register_body, &body));
  CHECK_EQ(*body.Find("ethereum_address")->AsString(), kOwner);
  // r, s as returned; v = 27 becomes 0 (the Passport API wants 0 or 1).
  const std::string sig = *body.Find("ethereum_signature")->AsString();
  CHECK_EQ(sig.size(), 132u);
  CHECK_EQ(sig.substr(130), "00");
  CHECK_EQ(sig.substr(0, 10), "0x11111111");
  CHECK_TRUE(rig.Index("api.chains") >= 0);
  CHECK_EQ(rig.Count("auth.token"), 1);  // the forced refresh that picks up the wallet claims
  // Now registered: accounts come straight from the token, no more registration traffic.
  rig.calls.clear();
  const RpcResult again = rig.Call("eth_requestAccounts", Arr({}));
  CHECK_EQ(*again.result.AsArray()->at(0).AsString(), kWallet);
  CHECK_EQ(rig.Count("api.register"), 0);
  CHECK_EQ(*rig.Call("eth_accounts", Arr({})).result.AsArray()->at(0).AsString(), kWallet);
}

TEST(Wallet_refuses_to_sign_for_a_wallet_whose_owner_is_not_the_tee_key) {
  WRig rig;
  rig.Login();
  // The ID token says the owner is kOwner, but the TEE would hand back a different key.
  const auto original = rig.http.handler;
  rig.http.handler = [&](const HttpRequest& r) {
    if (r.url == "https://tee.example.com/v1/wallet") return Resp(200, "{\"public_address\":\"0x3333333333333333333333333333333333333333\"}");
    return original(r);
  };
  const RpcResult r = rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_TRUE(!r.ok());
  CHECK_TRUE(r.error.message.find("Wallet address mismatch") != std::string::npos);
  CHECK_EQ(rig.Count("tee.sign"), 0);
  CHECK_EQ(rig.Count("relayer:eth_sendTransaction"), 0);
}

TEST(Wallet_bad_tee_signature_is_rejected) {
  WRig rig;
  rig.Login();
  const auto original = rig.http.handler;
  rig.http.handler = [&](const HttpRequest& r) {
    if (r.url == "https://tee.example.com/v1/wallet/sign/message") return Resp(200, "{\"signature\":\"0x1234\"}");
    return original(r);
  };
  CHECK_TRUE(!rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()})).ok());
  CHECK_EQ(rig.Count("relayer:eth_sendTransaction"), 0);
}

TEST(Wallet_requires_login_and_registration) {
  WRig rig;
  CHECK_TRUE(rig.auth->Init([] { Config c; c.client_id = kClient; c.authentication_domain = kDomain; c.redirect_uri = kRedirect; return c; }()).ok());
  CHECK_EQ(rig.Call("eth_sendTransaction", Arr({WRig::TxRequest()})).error.code, static_cast<int>(kRpcUnauthorized));
  CHECK_EQ(rig.Call("eth_requestAccounts", Arr({})).error.code, static_cast<int>(kRpcUnauthorized));
  CHECK_EQ(rig.Call("eth_accounts", Arr({})).result.AsArray()->size(), 0u);
  WRig rig2;
  rig2.Login(false);
  const RpcResult r = rig2.Call("eth_sendTransaction", Arr({WRig::TxRequest()}));
  CHECK_EQ(r.error.code, static_cast<int>(kRpcUnauthorized));
  CHECK_EQ(r.error.message, "Unauthorised - call eth_requestAccounts first");
  CHECK_EQ(rig2.Count("tee.sign"), 0);
}

TEST(Wallet_read_only_passthrough_and_misc_methods) {
  WRig rig;
  rig.Login();
  CHECK_EQ(*rig.Call("eth_chainId", Arr({})).result.AsString(), "0x34a1");
  CHECK_EQ(*rig.Call("eth_getBalance", Arr({Value(kWallet)})).result.AsString(), "0x10");
  const Value* last = nullptr;
  Value body;
  for (const HttpRequest& q : rig.reqs)
    if (q.url == "https://rpc.example.com" && q.body.find("eth_getBalance") != std::string::npos) {
      CHECK_TRUE(Value::Parse(q.body, &body));
      last = &body;
    }
  CHECK_TRUE(last != nullptr);
  CHECK_EQ(last->Find("params")->AsArray()->size(), 2u);
  CHECK_EQ(*last->Find("params")->AsArray()->at(1).AsString(), "latest");
  CHECK_EQ(rig.Call("eth_subscribe", Arr({})).error.code, static_cast<int>(kRpcUnsupportedMethod));
  CHECK_TRUE(rig.Call("im_addSessionActivity", Arr({})).ok());
}

TEST(Wallet_config_must_be_https) {
  WRig rig;
  rig.Login();
  WalletConfig cfg = WRig::Cfg();
  cfg.relayer_url = "http://relayer.example.com";
  rig.Build(cfg);
  CHECK_EQ(rig.Call("eth_chainId", Arr({})).error.code, static_cast<int>(kRpcInternalError));
  CHECK_TRUE(WalletConfig::Testnet().Valid(nullptr));
  CHECK_TRUE(WalletConfig::Mainnet().Valid(nullptr));
  WalletConfig trailing = WRig::Cfg();
  trailing.api_url = "https://api.example.com/";
  CHECK_TRUE(!trailing.Valid(nullptr));
}

TEST(Wallet_destroyed_client_silences_pending_callbacks) {
  WRig rig;
  rig.Login();
  rig.poll_statuses = {"PENDING"};
  bool called = false;
  rig.wallet->Request("eth_sendTransaction", Arr({WRig::TxRequest()}), [&](RpcResult) { called = true; });
  CHECK_TRUE(!rig.sched.queue.empty());  // waiting to poll again
  rig.wallet.reset();
  while (!rig.sched.queue.empty()) rig.sched.RunNext();
  CHECK_TRUE(!called);
}

namespace {
// Not an AuthClient: proves the wallet only needs the ITokenSource seam.
struct SignedOutTokens : imtbl::passport::ITokenSource {
  int calls = 0;
  void GetUser(std::function<void(imtbl::passport::UserResult)> done) override {
    ++calls;
    imtbl::passport::UserResult r;
    r.status.code = imtbl::passport::ErrorCode::kNotLoggedIn;
    done(std::move(r));
  }
  void RefreshUser(std::function<void(imtbl::passport::UserResult)> done) override { GetUser(std::move(done)); }
};
}  // namespace

TEST(Wallet_runs_against_any_token_source_and_answers_4100_when_signed_out) {
  WRig rig;
  SignedOutTokens tokens;
  rig.wallet = std::make_unique<WalletClient>(WalletClient::Deps{&rig.sched, &rig.http, &tokens}, WRig::Cfg());
  RpcResult out;
  bool called = false;
  rig.wallet->Request("eth_requestAccounts", Value::MakeArray(), [&](RpcResult r) { out = std::move(r); called = true; });
  while (!called && !rig.sched.queue.empty()) rig.sched.RunNext();
  CHECK_TRUE(called);
  CHECK_EQ(out.error.code, 4100);
  CHECK_TRUE(tokens.calls >= 1);
}
