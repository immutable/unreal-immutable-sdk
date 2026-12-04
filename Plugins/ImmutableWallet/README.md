# Immutable Wallet (native)

Supports Unreal Engine 5.5 to 5.8; compiled in CI only as part of the sample project on Linux. The zkEVM wallet for Unreal, native, with no webview. **Work in progress: not usable yet.** Needs the **ImmutableAuth** plugin (configured, with a signed-in user): Wallet takes tokens through Auth's `ITokenSource` and reuses its HTTP and timer ports. Plan and open questions: [docs/native-passport-scope.md](../../docs/native-passport-scope.md).

`ImmutableWalletCore` is an engine-free C++17 core, tested against fakes and against viem, **not** against the real Immutable, Magic or relayer services, and not in an engine. It talks to Auth only through `ITokenSource`: a test passes a fake.

## What exists

An EIP-1193 provider (`WalletClient::Request`) that follows `ts-immutable-sdk` `packages/wallet` as the game bridge runs it (`crossSdkBridgeEnabled = true`).

- **No private key in the SDK.** The owner key lives in Magic's TEE; signing is a REST call authorised by the Immutable ID token. This is why there is no secp256k1 here.
- Methods: `eth_requestAccounts` (registers the wallet on first use), `eth_accounts`, `eth_chainId`, `eth_sendTransaction` (returns the hash after the relayer submits it), `personal_sign`, `eth_signTypedData(_v4)`, read-only passthrough (`eth_getBalance`, `eth_call`, `eth_getTransactionReceipt`, ...).
- Flow for a transaction: nonce from the wallet contract, fee option from the relayer (fee transaction appended when non-zero), **guardian evaluation**, TEE signature over the Sequence sub-digest, relayer submit, poll for the hash (1 + 30 attempts, 1 s apart, like the TS SDK).
- If the guardian says a transaction or message needs confirmation, the request is rejected with `-32003`, same as the legacy bridge, unless you bind `OnConfirmationRequested` (it fires with a `Summary` of what would be signed, every call including the relayer fee, or the message; show all of it in your own UI, then call `RespondToConfirmation`). **That in-game path is a convenience for honest games, not a security boundary:** the game draws the dialog and answers it, so a compromised game can fake it. The protected path is hosted confirmation (below). The SDK has no confirmation UI of its own; with nothing bound the request is still rejected. The core logic is tested; the Unreal glue is not compiled in an engine.
- Hashing and encoding (ABI, meta-transaction digest, sub-digest, `execute` calldata, Sequence signatures, EIP-712, EIP-191) is checked **byte for byte against viem** (`Tests/passport/golden`, regenerated and diffed in CI). Keccak-256 is the vendored XKCP code (CC0), not ours: see `ThirdParty/xkcp/README.md`.

Deliberate differences from the TS SDK, all in the safe direction:

| | TS SDK | Here |
| --- | --- | --- |
| Guardian vs signing | in parallel | guardian first, so nothing is signed that it would refuse |
| Guardian reply without a boolean `confirmationRequired` | treated as approved | refused |
| `personal_sign` with hex that is not UTF-8 | decoded lossily, signs different text | rejected |
| `eth_signTypedData` `from` | not checked against the wallet | must be the connected wallet |
| Typed-data JSON numbers beyond 2^53 | n/a (bigint) | rejected; pass large values as strings |
| Nonce read errors | matches broader error text (including a generic one) as "wallet not deployed, nonce 0" | only "no data" or "execution reverted" |

Linked wallets, through the same `Immutable Wallet Request` node or `WalletRequest`: `im_getLinkedAddresses` (no params, returns the addresses linked to the account) and `im_linkExternalWallet` (params `[{"type":"io.metamask","walletAddress":"0x...","signature":"0x...","nonce":"..."}]`, returns the linked wallet). The game gets the EIP-712 signature and nonce from the external wallet itself: this SDK never holds that wallet's key. `type` is the wallet's EIP-6963 rdns, `External` or `WalletConnect`, never `Passport`. Linking needs a registered Passport wallet. Differences from the TS SDK: a signed-out `im_getLinkedAddresses` is an error rather than an empty list, and the server's error code (`ALREADY_LINKED`, `MAX_WALLETS_LINKED`, `DUPLICATE_NONCE`, `VALIDATION_ERROR`) is in the message. Endpoints (`GET /passport-profile/v1/user/info`, `POST /passport-profile/v2/linked-wallets`) are taken from the TS SDK's generated client and have only been tested against fakes.

Not ported: `im_signEjectionTransaction`, confirmation screens, and session-activity tracking (`im_addSessionActivity` is a no-op). Session activity makes the SDK send small background transactions from the player's wallet on the backend's instruction (`GET /v1/sdk/session-activity/check`); it needs a product decision, a known API URL per environment and player-visible consent, so it is not built. Batch transactions (several calls in one `eth_sendTransaction`) are also not built: they need backend confirmation of the relayer contract. Concurrent `eth_sendTransaction` calls race for a nonce, as in the TS SDK.


## Unreal module (`ImmutableWallet`)

`UImmutableWalletSubsystem` (Blueprint):

- `ConnectWallet`, `SendTransaction`, `SignMessage`, `SignTypedData`, `GetBalance`, `GetTransactionReceipt`, and raw `WalletRequest`. Each returns a `RequestId`; the answer arrives on `OnWalletResponse` with the JSON result or an EIP-1193 error code. Call `ConnectWallet` first (also after restoring a session): it sets the address the sign calls use, and the sign calls fail with 4100 until then.
- Wallet state: `IsWalletConnected`, `GetWalletAddress`, `OnWalletStateChanged` (fires on connect, and when the user signs out or a different user signs in).
- C++: `SendTransactionAndWait` and `WaitForTransactionReceipt` poll for the receipt (a status-0 receipt is `Reverted`, -32015). Blueprint async nodes: `Immutable Connect Wallet`, `Send Transaction`, `Send Transaction And Wait`, `Wait For Receipt`, `Sign Message`, `Wallet Request`; Failed carries an `EImmutableWalletError`.
- `Configure` replaces the settings at runtime (with Auto Initialize off).

Settings under Project Settings > Immutable Wallet: environment (Sandbox = zkEVM testnet, Production = mainnet), fee token, optional endpoint overrides. Keccak-256 is the vendored XKCP code (CC0): see `Source/ImmutableWalletCore/ThirdParty/xkcp/README.md`.

## Build note

`BuildPlugin` packages one plugin in isolation and cannot resolve the Auth dependency, so CI compiles Wallet as part of the sample project instead.

## Chain pinning

`WalletConfig::Mainnet()` and `Testnet()` set `expected_chain_id` (13371, 13473). If the RPC reports another chain, every call that needs the chain fails before anything is signed, so a wrong or hijacked RPC URL cannot make a player sign digests for another chain. A custom config with an empty `expected_chain_id` accepts whatever the RPC says.

## Hosted confirmation (outside the game process)

Turn on `Use Hosted Confirmation` (settings, or `FImmutableWalletConfig::bUseHostedConfirmation`). When the guardian asks for confirmation, the plugin opens Passport's own page in the system browser (`<passport domain>/transaction-confirmation/zkevm/transaction?...` or `.../message?...`, the pages the web SDK opens in a popup), the player approves there, and the wallet polls the guardian (`GET /guardian/v1/transactions/{id}`, `/messages/{id}`, `/erc191-messages/{id}`) every 2 s until `status` is `confirmed`, for at most 5 minutes. Only then does it sign.

Why this protects the player: the approval is recorded server-side by the page with the player's own session, in another process, and the **relayer independently refuses an unconfirmed transaction** (`TransactionAuthorised` in `evm-relayer` fetches the guardian transaction with the caller's JWT and requires `status == confirmed`; `MessageAuthorised` does the same for messages). A compromised game can neither draw the page nor mark the transaction confirmed. The URL is built from the configured Passport domain and server-issued ids only.

- It takes precedence over `OnConfirmationRequested`. Without the option, behaviour is unchanged.
- The guardian has only `pending` and `confirmed`; declining is not recorded. A player who closes the page is a timeout, or call `CancelPendingConfirmation` (-32003).
- **Off by default and unverified against the live pages:** it is built from the guardian source and the TS SDK, not run. Open with Immutable: does the page work in a normal browser tab (it reports through `postMessage` to its opener, which a tab does not have), does it take the session from the system browser. (The token scope question is settled: the relayer calls the same `GET /guardian/v1/transactions/{id}` with the SDK's own bearer token when it submits a transaction, so that token can read it.)
- Browser launch is `FPlatformProcess::LaunchURL` on every platform (no in-app browser), so on Android and iOS the player leaves the game and comes back by hand.

## Relayer fee cap

`MaxFeeWei` (default empty = no cap) refuses a relayer fee above the cap, before the guardian or any signing.
