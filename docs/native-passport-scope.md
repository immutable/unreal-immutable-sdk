# Native Passport for Unreal: scope, design and estimate

Status: scoped. M1 (identity) and M2 (wallet) cores and the Unreal glue are written, checked against viem and fake services only (see `Plugins/ImmutablePassport/README.md`); nothing has run against the real backends or in an engine, and consoles are not started. Written against `ts-immutable-sdk` at `06508eb3a` (2026-08-07) and the legacy v1 plugin (removed from this branch; see the last v1 release tag).

## 1. What exists today

The legacy plugin is **not** a pure webview. It is split:

| Concern | Where it runs today |
|---|---|
| Opening the login page | **Native**: Custom Tabs (Android), ASWebAuthenticationSession (iOS/Mac), protocol handler (Windows). About 1,000 lines across `ImmutablePKCEWindows.cpp`, `ImmutableMac`, `ImmutableIOS`, `ImmutableAndroidJNI` and the Java activity. |
| PKCE verifier/challenge, `/authorize` URL, code exchange, refresh, logout URL | **JS** in `Web/index.js` (1.2 MB bundle of the TS SDK), run in CEF through `ImtblJSConnector` |
| Token storage | **JS**: IndexedDB inside the CEF profile. The only thing the C++ side saves is one flag, `bWasConnectedViaPKCEFlow`. Nothing uses Keychain, Keystore or DPAPI. |
| Wallet: registration, nonce, meta-tx build, signing, relayer, guardian | **JS** |

Calls that cross the bridge (`PASSPORT_FUNCTIONS` in `game-bridge/src/index.ts`): `init`, `getPKCEAuthUrl`, `loginPKCE`, `relogin`, `logout`, `getAccessToken`, `getIdToken`, `getEmail`, `getPassportId`, `getLinkedAddresses`, `storeTokens`, `connectEvm`, `zkEvmRequestAccounts`, `zkEvmGetBalance`, `zkEvmSendTransaction`, `zkEvmSendTransactionWithConfirmation`, `zkEvmGetTransactionReceipt`, `zkEvmSignTypedDataV4`.

Platforms with Passport code paths: Android, iOS, Mac, Windows (loopback sign-in, or a custom scheme you forward to `HandleRedirect`), Linux (same, libsecret store). Consoles: the device-code flow and a secure-store hook only, unverified on any console.

So "native Passport" means **replacing the JS**, not the browser launch. That part already exists and can be reused and hardened.

## 2. What the JS actually does (read from source)

Roughly 4,000 lines of TS logic matter (auth + wallet total about 8,400; the rest is web popups and overlays).

**Auth** (`packages/auth`): PKCE `S256` authorize URL on `auth.immutable.com`; `POST /oauth/token` for the code exchange; refresh-token grant via `oidc-client-ts` with a single-flight guard; token revoke and `end_session_endpoint` on logout; JWT payload decode (no signature check). Scope `openid offline_access profile email transact`, audience `platform_api`.

**Wallet** (`packages/wallet`):
- **No private key in the SDK.** Signing is a REST call to Magic's TEE (`tee.express.magiclabs.com`: `createWallet`, `signMessage`) with `Authorization: Bearer <idToken>`. This is the single biggest de-risk: no secp256k1, no key generation, no key storage.
- Registration: sign a fixed message via the TEE, then `createCounterfactualAddressV2` on the Passport API.
- Transactions: read nonce from the zkEVM RPC (`readNonce`), build meta-transactions, ABI-encode, keccak, wrap in the Sequence sub-digest (`\x19\x01 ‖ chainId ‖ wallet ‖ digest`), sign via the TEE, append flag `02`, pack Sequence v1 signature, submit to the relayer (`eth_sendTransaction`, `im_getFeeOptions`, `im_getTransactionByHash`, `im_sign`, `im_signTypedData`).
- Guardian: `evaluateTransaction`, `evaluateMessage`, `evaluateErc191Message`. **When confirmation is required and `crossSdkBridgeEnabled` is true (which the game bridge always sets), the TS SDK throws `TRANSACTION_REJECTED`.** There are no confirmation popups in Unreal today. Native parity means the same behaviour.
- Typed data: generic EIP-712 hashing over arbitrary JSON (`viem.hashTypedData`).

**Crypto surface for native:** keccak256, SHA-256, CSPRNG, ABI encoding of one tuple array, EIP-712 hashing, EIP-191 hashing, packed encoding, 256-bit integer shift/add for the nonce. Nothing else.

Read since: `transactionHelpers.ts` (fee options, deploy-on-first-tx) and the provider; both are ported. Still unread and not ported: `sessionActivity`, `linkExternalWallet`, `relogin`/`storeTokens` semantics.

## 3. Why do this at all

Reasons that hold up:
1. **Consoles and Linux** have no CEF. The bridge can never run there. (But see open question 2: login on a console needs a device flow that I could not find upstream.)
2. **Engine-version fragility.** The bridge depends on `WebBrowser` / `WebBrowserWidget`, which changes between engine versions. Whether the legacy plugin works on 5.8.1 is unverified.
3. **Token storage** moves from browser storage on disk to the OS keystore.
4. Smaller shipped footprint and no 1.2 MB JS bundle to keep in step with the TS SDK.

Reasons it is not free: a second implementation of wallet code must be kept in step with the TS SDK and the backend, and wallet code is where bugs cost users money.

## 4. Recommended design

Same shape as the Audience plugin, for the same reasons.

- **Three plugins: `ImmutableAudience`, `ImmutableAuth`, `ImmutableWallet`**, so a game takes only what it uses (the Unity SDK also ships Audience and Passport separately). Wallet depends on Auth, through the small `ITokenSource` interface that lives in Auth (the dependency points one way, so the interface sits in the lower plugin); Audience depends on neither. Unreal builds every module of an enabled plugin, which is why this is separate plugins rather than modules of one. The legacy v1 plugin was removed in v2.
- **Cross-plugin linking:** the Auth core has no export macros of its own; `Export.h` maps `IMTBL_API` to the module's `IMMUTABLEAUTH_API` for the few pieces Wallet links against (`Value`, `Url`, `Crypto`). Missing one shows up as a Linux link error in the engine build (hidden visibility), not in the CMake tests.
- **Engine-free core** (`namespace imtbl::passport`, C++17, `-fno-exceptions -fno-rtti`, single-threaded, `Tick()`-driven) with ports: `IHttpClient`, `IClock`, `IRandom`, `ISecureStore`, `IBrowserSession`. Runs in CI on hosted Linux/macOS/Windows with sanitizers, with no engine.
- **One public API.** The Unreal layer implements the existing `UImmutablePassport` surface (same Blueprint async actions), so moving from bridge to native is a setting, not a rewrite. An `IPassportBackend` interface has two implementations: bridge and native.
- **Three milestones, shippable separately:**
  - **M1, identity only:** login, logout, tokens, refresh, email, passport ID. No wallet crypto. Low risk, and enough for customers who only need a verified identity.
  - **M2, wallet:** registration, balance/reads, send transaction, typed data, personal sign, guardian-reject parity. This is the part that needs the security review.
  - **M3, consoles/Linux:** only after the backend confirms a device-code flow (open question 2).

### Security requirements (gates, not polish)
- PKCE `S256`, 32-byte CSPRNG verifier, `state` compared in constant time, one pending login at a time.
- Parse the redirect properly: percent-decode, handle `error` and `error_description`, reject duplicate parameters. The legacy C++ does neither: it splits on `?` and `&` by hand (`ImmutablePassport.cpp:613-640`) and patches the auth URL with `Replace(" ", "+")` (line 466).
- Validate `iss`, `aud`, `exp` on the ID token. OIDC Core 3.1.3.7 permits skipping the signature check for tokens received directly from the token endpoint over TLS, which is the case here; the TS SDK skips all checks, so this is stricter than the reference.
- Refresh token in the OS keystore only: Keychain (`AfterFirstUnlockThisDeviceOnly`), Android Keystore-wrapped blob, DPAPI on Windows. Access and ID tokens held in memory only. Never log tokens or request bodies.
- Redirect URI: prefer claimed HTTPS links (App Links, Universal Links) over custom schemes on mobile, and loopback with an ephemeral port on desktop (RFC 8252 sections 7.2 and 7.3). Both depend on what the auth server allows per client (open question 1).
- Single-flight refresh with rotation handling and a skew margin; a failed refresh must not log the user out on a transient network error.
- Crypto: vendor one small audited keccak implementation; use platform SHA-256 and CSPRNG; **golden vectors generated from the TS SDK** for every digest (see testing).
- External security review before M2 ships. Book it early; lead time is outside our control.

### Testing
- **Digest-level differential tests.** The TS SDK (`viem`) is the oracle. A script generates vectors (meta-transaction digests, sub-digests, EIP-712 hashes, Sequence signature encodings, ABI encodings) and the C++ core must match byte for byte. TEE signatures are not compared; the digest going in is. In test tooling only, recover the signer from the returned signature to confirm it signs the digest we sent.
- Recorded HTTP fixtures for the auth, TEE, guardian, relayer and Passport endpoints, plus fault injection (429, 5xx, truncated bodies, clock skew, refresh races).
- Same CI layers as `docs/ci.md`; real-device login on an iOS, an Android and a Windows machine against sandbox.

## 5. Estimate

Engineer-weeks for one engineer who knows Unreal and mobile native, AI-assisted. These come from line counts and what I read; they are not measured.

| Phase | Work | Weeks |
|---|---|---|
| 0 | Decisions and backend answers (section 6); mostly waiting time | 1 |
| 1 | M1 core: PKCE, token exchange, refresh, token model, tests | 2 to 3 |
| 2 | M1 platform: secure storage x4, harden the four login sessions, Unreal glue, API parity, device testing | 3 to 5 |
| 3 | M2 core: crypto + golden vectors, TEE/guardian/relayer/RPC clients, provider (send, sign, register, deploy) | 4 to 6 |
| 4 | M2 Unreal glue, sample, sandbox end-to-end, migration notes | 2 to 3 |
| 5 | Security review fixes, docs, release | 2 to 3 |
| | **Total, desktop and mobile, no consoles** | **14 to 21** |

M1 alone is about 6 to 9 weeks. Consoles are not estimated: they depend on open question 2 and on platform SDKs under NDA.

## 6. Open questions that gate the plan

1. **Redirect policy per client.** Redirect URIs are matched exactly (no wildcards, no fragments), so a loopback redirect needs a registered fixed port; whether the server (Ory Hydra) also accepts any port for `127.0.0.1` is unconfirmed. Custom schemes and HTTPS links are exact-match too. The v1 plugin (1.11.5) had **no** loopback or Linux sign-in: it used a custom protocol with a registry watcher on Windows and `ASWebAuthenticationSession` on Mac, so a registered custom-scheme URI is the one known to work today. Which redirect URIs customers register in Hub is still to ask.
2. **Console login.** Backend source (platform-services) shows `/oauth/device/code` is implemented and branded, **per client**: the client must have `enable_device_code_grant_type` set. I could not confirm it is enabled for any production client. Ask for it on the console client before relying on `LoginWithDeviceCode`. (The first scoping pass found no device flow in the TypeScript SDKs: they do not use it.)
3. **Magic TEE for native clients.** The TEE call is authorised by the Immutable ID token. Is that contract stable and supported for non-browser callers, and are there rate or origin restrictions? The bridge sends a fake referrer (`imtblgamesdk.local`) for the RPC.
4. **Migration.** Existing users' tokens sit in CEF IndexedDB and cannot be read natively. Assume one forced re-login on switch. Is that acceptable?
5. **Guardian confirmation.** Native parity means "rejected" when confirmation is required. If a customer needs real confirmation, that is a separate feature (system-browser confirmation page) and not in this estimate.
6. **Does the legacy plugin work on UE 5.8.1 today?** This decides whether native Passport is urgent or just desirable.

## 7. Risks

- Backend contract drift between the TS SDK, the relayer and the TEE; a second client doubles the places to keep in step. Mitigation: digest-level tests against the TS SDK on every TS release.
- Unread TS code (`transactionHelpers`, `sessionActivity`, `linkExternalWallet`) could add 1 to 2 weeks.
- Android: OEM browsers without Custom Tabs, process death during login, and back-button cancel all need device-matrix testing. This is the main source of schedule slip in phase 2.
- Security review lead time.
