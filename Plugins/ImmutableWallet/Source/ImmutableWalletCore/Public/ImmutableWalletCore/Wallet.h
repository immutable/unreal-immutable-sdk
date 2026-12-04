#pragma once

// Passport zkEVM wallet (milestone M2): an EIP-1193 style provider on top of ITokenSource.
//
// What it does, and what it does not hold: no private key ever exists in this SDK. The wallet's owner key lives in
// Magic's TEE and signs over REST, authorised by the Immutable ID token. Meta-transactions are built, hashed and
// wrapped here (checked byte for byte against viem in Tests/passport), signed by the TEE, and submitted through
// Immutable's relayer after Immutable's guardian has evaluated them.
//
// Behaviour follows ts-immutable-sdk packages/wallet (06508eb3a) with crossSdkBridgeEnabled = true, i.e. what the
// legacy Unreal bridge does today: if the guardian says a transaction or message needs confirmation, the request is
// rejected (-32003) unless the host installs a ConfirmationHandler, in which case the player decides. The core has no UI. Deliberate differences are listed in README.md.
//
// Single-threaded, callback-driven, like AuthClient. Requests that change state are not serialised: two concurrent
// eth_sendTransaction calls race for the same nonce, as in the TS SDK.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "ImmutableAuthCore/TokenSource.h"
#include "ImmutableAuthCore/Ports.h"
#include "ImmutableAuthCore/Value.h"

namespace imtbl::passport {

// EIP-1193 / JSON-RPC error codes, as the TS provider uses them.
enum RpcCode : int {
  kRpcUserRejected = 4001,
  kRpcUnauthorized = 4100,
  kRpcUnsupportedMethod = 4200,
  kRpcServerError = -32000,
  kRpcTransactionRejected = -32003,
  kRpcTransactionReverted = -32015,
  kRpcInvalidParams = -32602,
  kRpcInternalError = -32603,
};

struct RpcError {
  int code = 0;  // 0 = no error
  std::string message;
};

struct RpcResult {
  RpcError error;
  Value result;
  bool ok() const { return error.code == 0; }
};

struct WalletConfig {
  std::string rpc_url;      // zkEVM JSON-RPC
  std::string relayer_url;  // <relayer_url>/v1/transactions
  std::string api_url;      // guardian, Passport and chain-list APIs
  std::string tee_url = "https://tee.express.magiclabs.com";
  // Immutable's public Magic identifiers (the same values ship in the TS SDK).
  std::string magic_api_key = "pk_live_10F423798A540ED7";
  std::string magic_provider_id = "aa80b860-8869-4f13-9000-6a6ad3d20017";
  std::string fee_token_symbol = "IMX";  // token used to pay relayer fees
  // Submit a wallet-deploying transaction before the first message signature (some verifiers need a deployed wallet).
  bool force_scw_deploy_before_message_signature = false;
  int relayer_poll_retries = 30;       // after the first attempt
  double relayer_poll_interval_seconds = 1.0;

  // Decimal chain id the RPC must report; empty accepts whatever it says. Testnet() and Mainnet() set it, so a wrong or
  // hijacked RPC URL cannot get the player to sign digests for another chain.
  std::string expected_chain_id;

  // Optional ceiling for the relayer's fee, in wei of the fee token (decimal). The relayer names the price and the
  // recipient, and both go into the batch the player signs; with a cap, a compromised relayer cannot ask for more.
  // Empty: no cap (the guardian still evaluates the batch). A sensible value depends on the fee token.
  std::string max_fee_wei;

  // Passport's hosted confirmation pages (the same ones the web SDK opens), e.g. https://passport.immutable.com. Used
  // only when a browser opener is set (SetBrowserOpener). Empty disables the hosted flow.
  std::string passport_domain;
  double confirmation_poll_interval_seconds = 2.0;
  int confirmation_timeout_seconds = 300;

  static WalletConfig Testnet();  // Immutable zkEVM Testnet (chain 13473)
  static WalletConfig Mainnet();  // Immutable zkEVM (chain 13371)
  bool Valid(std::string* why) const;  // all URLs must be https
};

// What the guardian asked the player to confirm. Keep it simple: the game shows its own UI.
struct ConfirmationRequest {
  bool is_transaction = false;  // false: a message or typed-data signature
  // What would be signed, as text for the confirmation dialog: every call of a transaction (target, value in wei, data),
  // including the relayer fee, or the message or typed data. Show all of it: it is the part the player is agreeing to.
  std::string summary;
};
// Called when the guardian says a request needs the player's confirmation. Call `answer(true)` to
// continue, `answer(false)` to refuse. Calling it more than once is ignored; never calling it leaves
// the request pending. With no handler set, such requests are rejected (-32003).
using ConfirmationHandler = std::function<void(const ConfirmationRequest&, std::function<void(bool)> answer)>;

// Opens a URL in the system browser (not a webview). Returns false if it could not.
using BrowserOpener = std::function<bool(const std::string& url)>;

class WalletClient {
 public:
  struct Deps {
    IScheduler* scheduler;
    IHttpClient* http;
    ITokenSource* auth;  // must outlive the WalletClient
  };
  WalletClient(Deps deps, WalletConfig config);
  ~WalletClient();
  WalletClient(const WalletClient&) = delete;
  WalletClient& operator=(const WalletClient&) = delete;

  // EIP-1193 request. `done` is called exactly once, except that destroying the client silences pending ones.
  //
  // Supported: eth_requestAccounts (registers the wallet on first use), eth_accounts, eth_chainId,
  // eth_sendTransaction (returns the transaction hash), personal_sign, eth_signTypedData / eth_signTypedData_v4,
  // im_addSessionActivity (no-op), im_getLinkedAddresses (params none, result: array of addresses),
  // im_linkExternalWallet (params [{type, walletAddress, signature, nonce}], result: the linked wallet; needs a
  // registered Passport wallet and an EIP-712 signature made by the external wallet), and read-only passthrough: eth_getBalance, eth_getCode, eth_getTransactionCount,
  // eth_getStorageAt, eth_call, eth_estimateGas, eth_gasPrice, eth_blockNumber, eth_getBlockByHash,
  // eth_getBlockByNumber, eth_getTransactionByHash, eth_getTransactionReceipt.
  void SetConfirmationHandler(ConfirmationHandler handler);

  // Confirmation outside the game process. When the guardian asks for confirmation and an opener is set, the request is
  // approved on Passport's hosted page in the system browser, and the wallet polls the guardian until the server says
  // `confirmed`. The relayer refuses unconfirmed transactions on its own, so skipping this only fails later. A game
  // cannot answer for the player. Takes precedence over the ConfirmationHandler. Closing the browser is not
  // detectable: call CancelPendingConfirmation (or wait for confirmation_timeout_seconds).
  void SetBrowserOpener(BrowserOpener opener);
  // Rejects the request waiting for hosted confirmation, if any (-32003 "declined").
  void CancelPendingConfirmation();

  void Request(const std::string& method, const Value& params, std::function<void(RpcResult)> done);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace imtbl::passport
