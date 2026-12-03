# Immutable Passport (native)

Passport for Unreal (native, no webview): sign-in and the zkEVM wallet, with no webview. **Work in progress: not usable yet.** This replaces the v1 JS-bridge plugin, which is gone from this branch; v1 stays at its last release tag.

Plan, design and open questions: [docs/native-passport-scope.md](../../docs/native-passport-scope.md).

## What exists

`ImmutablePassportCore` is an engine-free C++17 core. Everything below is tested against fakes and against viem, **not** against the real Immutable, Magic or relayer services, and not in an engine.

### M1: sign-in (`Auth`)

- Authorization Code + PKCE (S256) login in the system browser, with strict redirect parsing, constant-time `state` check, single-use codes, and a login timeout.
- Token exchange, ID token checks (`iss`, `aud`, `exp` with 300 s leeway, `sub`), single-flight refresh with rotation, logout with best-effort revoke.
- Only the refresh token is persisted, and only through `ISecureStore`, keyed per client ID and auth domain. Access and ID tokens stay in memory. A failed secure write fails the login rather than falling back.
- A refresh that fails with `invalid_grant` ends the session. Network errors, 5xx and 429 keep it. A rotated refresh token is kept even when the ID token it came with is rejected.
- A forged or malformed redirect cannot cancel a login in progress; a login superseded by logout has its token revoked.

### M2: wallet (`Wallet`)

An EIP-1193 provider (`WalletClient::Request`) that follows `ts-immutable-sdk` `packages/wallet` as the game bridge runs it (`crossSdkBridgeEnabled = true`).

- **No private key in the SDK.** The owner key lives in Magic's TEE; signing is a REST call authorised by the Immutable ID token. This is why there is no secp256k1 here.
- Methods: `eth_requestAccounts` (registers the wallet on first use), `eth_accounts`, `eth_chainId`, `eth_sendTransaction` (returns the hash after the relayer submits it), `personal_sign`, `eth_signTypedData(_v4)`, read-only passthrough (`eth_getBalance`, `eth_call`, `eth_getTransactionReceipt`, ...).
- Flow for a transaction: nonce from the wallet contract, fee option from the relayer (fee transaction appended when non-zero), **guardian evaluation**, TEE signature over the Sequence sub-digest, relayer submit, poll for the hash (1 + 30 attempts, 1 s apart, like the TS SDK).
- If the guardian says a transaction or message needs confirmation, the request is rejected with `-32003`. There is no confirmation UI, same as the legacy bridge.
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

Not ported: session-activity tracking (`im_addSessionActivity` is a no-op), `im_signEjectionTransaction`, confirmation screens, `linkExternalWallet`. Concurrent `eth_sendTransaction` calls race for a nonce, as in the TS SDK.

Tests: `sh Tests/passport/run_local.sh`, or CMake (`cmake -S Tests/passport -B build -G Ninja && cmake --build build && ctest --test-dir build`; verified on macOS). 66 tests; clean under ASan and UBSan.

`Tools/passport-harness` runs the real core from a terminal against the live **sandbox** services, to find out whether the Magic TEE, relayer and guardian accept a native caller. See its README.

## Unreal module (`ImmutablePassport`, never compiled)

`UImmutablePassportSubsystem` (Blueprint):

- Sign-in: `Login`, `HandleRedirect`, `CancelLogin`, `RequestUser`, `Logout`; `OnLoginComplete` / `OnUserReady` / `OnLogoutComplete`.
- Wallet: `ConnectWallet`, `SendTransaction`, `SignMessage`, `SignTypedData`, `GetBalance`, `GetTransactionReceipt`, and raw `WalletRequest`. Each returns a `RequestId`; the answer arrives on `OnWalletResponse` with the JSON result or an EIP-1193 error code. Call `ConnectWallet` first (also after restoring a session): it sets the address the sign calls use.

Settings under Project Settings > Immutable Passport: client ID, redirect URI, environment (Sandbox = zkEVM testnet, Production = mainnet), fee token, optional endpoint overrides.

No crypto is hand-rolled. SHA-256 and random bytes come from the platform:

| | SHA-256 | Random | Secure store |
|---|---|---|---|
| Mac, iOS | CommonCrypto | `SecRandomCopyBytes` | Keychain (`AfterFirstUnlockThisDeviceOnly`). Exercised on macOS with a standalone harness: set, overwrite, get, erase all work. |
| Windows | BCrypt | `BCryptGenRandom` | DPAPI blob in `Saved/`. Unverified. |
| Android | engine OpenSSL | `/dev/urandom` | Android Keystore: a non-exportable AES-256-GCM key (StrongBox when available) encrypts the token; ciphertext in app-private prefs. **Written, never compiled or run.** |
| Linux | engine OpenSSL | `/dev/urandom` | **None: fails closed**, so login fails rather than store the token unprotected. |

The only other SHA-256 in the repository is a test-only reference in `Tests/passport/test_sha256.h`, checked against FIPS 180-4 vectors.

## What does not exist yet

- Compiling and running either module in an engine (none is installed here). Engine API usage, the OpenSSL include on Android/Linux, the XKCP C files under UBT and MSVC, and the Windows code are untested.
- Anything against the real services. Endpoints and request shapes are taken from `ts-immutable-sdk`; whether the Magic TEE accepts non-browser callers, and what the relayer and guardian do with native clients, is open question 3 in the scope doc.
- **External security review.** This is wallet code that moves money; it must not ship before one.
- Linux secure store.
- Android has never been built: the Java (Keystore, Custom Tab, redirect activity), the UPL and the JNI glue are unverified. Not built: Custom Tab dismissal detection (a dismissed tab leaves the login pending until it times out or a new one starts), and iOS/Mac hardened login sessions.
- Redirect capture: Android has it (a redirect activity registered from `AndroidRedirectScheme` / `AndroidRedirectHost` in settings, feeding `HandleRedirect`; set the host for a verified HTTPS App Link, which beats a custom scheme that another app can claim). On other platforms the app must call `HandleRedirect` with the URL it receives; iOS Universal Links and ASWebAuthenticationSession are not built.
- Consoles (milestone M3).
