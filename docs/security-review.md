# Security review: Auth and Wallet plugins

Reviewer: Claude (Sonnet 5.5), a read-through of the sources on `feat/unreal-sdk-v2`, not an independent audit. Read in full: `Auth.cpp`, `Url.cpp`, `Jwt.cpp`, `Crypto.cpp`, `Wallet.cpp`, the Unreal ports, the loopback listener, the new desktop redirect spool, the Android UPL and Java, the Apple and Linux stores. Read in part: `Eth.cpp` (address, hex and integer parsing only), `Value.cpp` (depth limit only). **Not reviewed:** EIP-712 hashing, ABI encoding and the signature packing in `Eth.cpp` beyond the parsers (they have golden-vector tests; an external review should cover them), the Keccak/XKCP sources, `ApplePlatform.mm` line by line. Nothing here was run in an engine, so every finding about Unreal glue is from reading the code.

An external review of Wallet is still required before real money flows (see `Plugins/ImmutableWallet/README.md`).

## Fixed in this review

| # | Finding | Fix |
|---|---|---|
| 1 | Wallet: the chain id came from the RPC unchecked. A wrong or hijacked `rpc_url` could get the player to sign digests (and send guardian and relayer requests) for another chain. | `WalletConfig::expected_chain_id`, set by `Mainnet()` and `Testnet()`; mismatch fails before any signing. Test added. |
| 3 | Wallet: no confirmation outside the game process (a compromised game could answer its own dialog). | Hosted confirmation: Passport's page in the system browser, polled via the guardian, plus the relayer's own server-side check (opt-in; unverified against the live pages). |
| 2 | Wallet: the confirmation callback carried only `is_transaction`, so a dialog could not show what the player was approving, and a confirmation without details protects nothing. | `ConfirmationRequest::summary` and the Blueprint delegate's `Summary` hold every call (target, value, data, including the relayer fee), or the message or typed data. |

## Open, in order of concern

**Medium**
1. **The in-game confirmation is not a security boundary** (known, documented); hosted confirmation (above) is, once enabled and verified. The game draws the dialog and answers it, and any code in the game process can call `SendTransaction` when the guardian does not ask for confirmation. Only a confirmation outside the game process fixes this (see "hosted confirmation page" in the README). Also note `WalletRequest` exposes the whole JSON-RPC surface to Blueprint and any plugin.
2. **The relayer sets the fee.** `tokenPrice` and `recipientAddress` from `im_getFeeOptions` go into the signed batch with no cap. The guardian evaluates the batch including the fee, so Immutable's own policy is the control. Decided against a client-side cap.
3. **Windows protocol handler argument injection** (new, custom-scheme sign-in). The registered command is `"exe" "%1"`. A browser that does not percent-encode `"` in a custom-scheme link could let a web page append engine arguments (`-ExecCmds=...`), and the engine parses its command line before the plugin runs. Modern browsers encode quotes, but this is the class of bug Electron and others shipped fixes for. Prefer the loopback redirect; the plugin cannot filter arguments the engine has already consumed.
4. **TEE signatures and address are not verified locally.** The plugin has no secp256k1 (deliberately, no hand-rolled crypto), so the signature the TEE returns and the owner address it reports are trusted. For registration the address is checked against the profile claim when one exists; otherwise a bad TEE response fails on chain or at the API, not in the client.

**Low**
5. **ID token signature is not verified** (no JWKS). OIDC Core 3.1.3.7 allows this when the token comes straight from the token endpoint over TLS, and the code checks `iss`, `aud`, `exp`, `sub` stability across refreshes. It relies on the engine's HTTP stack validating certificates, which the plugin does not weaken. If a game server consumes the ID token it must verify the signature itself.
6. **Same-user processes.** DPAPI (Windows) protects against other users, not other processes of the same user; Android Keystore, Keychain and Secret Service behave similarly. The spool directory and the loopback port are open to same-user processes by design, and neither can complete or cancel a login because `state` is checked first (tested).
7. **Android backup.** The Keystore-encrypted prefs file is eligible for auto-backup while the key is not; a restore yields undecryptable data, which the store handles by regenerating the key. Excluding the file from backup (`dataExtractionRules`) would avoid the oddity. Not done.
8. **Error text from servers** (`Preview` of the response, `error_description`) is returned to the game and may be logged by it. No tokens are logged by the plugins (no `UE_LOG` prints a URL or token).
9. **Crashed game looks alive for 5 s** in the redirect spool; a link opened then is lost and the player retries.
10. **A fixed chain id for custom configs**: only `Mainnet()` and `Testnet()` are pinned.

## Checked and found sound

- PKCE S256 with a 256-bit verifier and state from the OS CSPRNG, no fallback; `state` compared in constant time before the code is used; the verifier never leaves the process except in the secure store; an authorization code is single-use and the pending record is erased before the exchange.
- Redirects that fail before the state matches leave the login pending, so another app, a web page or a spool write cannot cancel a login.
- A refresh cannot switch accounts (`sub` pinned); a late exchange after cancel or logout is dropped and its refresh token revoked; failed secure writes fail the login and revoke instead of keeping a token unprotected.
- Loopback: 127.0.0.1 only, no address reuse, exact path, Host header check against rebinding, size and time caps, 404 for everything else.
- All service URLs must be https; the device-code verification URLs must be https.
- Windows token files are replaced atomically; Android redirect activity trusts nothing in the URL.
- Guardian is consulted before signing; an unclear guardian answer is a refusal; `personal_sign` refuses invalid UTF-8 rather than signing different text; the signer must be the connected wallet address; typed-data `chainId` is pinned to the connected chain.
- JSON parsing is depth-limited (64); addresses are checksum-validated when mixed case; hex and integer inputs are strict.

## Not covered

Dependency review (XKCP, androidx.browser), supply-chain and build-signing questions, the backend (guardian, relayer, Hydra), a fuzz run over the new parsers beyond the existing corpus, and any dynamic testing on a device.

## Update: hosted confirmation

Read from the guardian and evm-relayer sources: the relayer refuses transactions the guardian has not marked `confirmed`, so a skipped or faked in-game confirmation already fails server-side for transactions; the hosted flow adds the player-visible, out-of-process approval and a client that waits for it. The guardian has no `rejected` status. The relayer reads the same status endpoint with the SDK's own bearer token, so the token scope is fine; it also has a `MessageAuthorised` check (its body not read). Still unverified: the confirmation page in a plain browser tab and the exact message-status semantics.

## Second review: all three plugins (Audience, Auth, Wallet)

Three independent read-only passes (one per plugin) over the sources on `feat/unreal-sdk-v2` at `0767b8d`, then the claims marked **checked** re-read by the author of this file. Same limits as above: reading only, nothing run on a device, no external auditor. Audience had not been reviewed before. Items marked *unverified* depend on engine, OS or backend behaviour nobody tested.

**Not read:** XKCP C sources, tests, the platform HTTP stack, `LaunchURL` internals, backend services. Wallet: `Value.cpp`/`Url.cpp` read in part. Audience: five small headers skimmed.

### Medium

| # | Plugin | Finding | Status |
|---|---|---|---|
| 11 | Wallet | **Hosted confirmation degrades to the in-game dialog.** Hosted runs only if the guardian response carries a `transactionId`/`messageId` (`Wallet.cpp:391`); otherwise it falls through to the game's handler, which the subsystem always installs (`ImmutableWalletSubsystem.cpp:154`). Any game code can then answer `true`. This weakens the claim in item 1/3 above: hosted confirmation is a boundary only if the id is always present. The message id key name is unverified against the live guardian. | **checked**, fixed: with hosted on, a missing id fails closed and the in-game handler is not installed |
| 12 | Audience | **Consent downgrade does not purge queued events.** After `SetConsent(None/Anonymous)` events captured at Full (userId, ad ids, purchase tokens) stay in memory and on disk and upload later (`Audience.cpp:299`, a comment says "not purged"). `EraseAndStop` does purge. | **checked**, **decision needed**: a test and the README deliberately keep queued events across a revoke ("captured level is kept"); purging changes product behaviour, so it is not done |
| 13 | Audience | **A lost or failed consent write restores the older level.** A failed `Save` only raises an error; on Windows `WriteAtomic` deletes the target before the move (`UnrealPorts.cpp:64`), so a crash loses the file and the next launch uses `DefaultConsent`. Shipped default is None, so impact is limited to games that raise it. | **checked**, mitigated: `Load` recovers the complete `.tmp` value and a failed `Save` is retried once; a persistent write failure still only raises an error |
| 14 | Audience | **"Anonymous" is a persistent id plus a fingerprint.** `deviceId` is sent at Anonymous, survives `Reset()`, and every message carries OS, locale, timezone, screen size. Documented design, but the privacy labelling ("anonymous", `NSPrivacyTracking` false) should be reviewed by whoever owns it. | reported |
| 15 | Auth | **A generation bump can lose a rotated refresh token.** `CancelPending()` bumps `gen` (new login, cancel, timeout) even while signed in; a refresh in flight is then discarded including its new token and restarts with the old one (`Auth.cpp:489-498`, `294`, `330`). If the server rotates with reuse detection, the old token is rejected, the session is cleared and the family may be revoked. Rotation enabled: *unverified*. | **checked**, fixed: a refresh is dropped as stale only when the session's refresh token actually changed; test added |
| 16 | Auth | **A future-dated heartbeat never expires** (`DesktopRedirect.cpp:36`: no lower bound) and `SpoolLaunchRedirect` returns "alive" even when the spool write failed (`:89`). A clock step back, restored VM snapshot or a planted `alive` file makes every later launch with the redirect URL spool it and exit silently. Worse than item 9 above. | **checked**, fixed: the heartbeat must be within 5 s in either direction and the game exits only if the spool write succeeded |
| 17 | Auth | **The redirect URL may be treated by the engine as a startup map/net URL** before any plugin code runs. Different from item 3 (argument injection). *Unverified.* | reported |
| 18 | Auth | **`ApplePlatform.mm`**: ARC is never enabled in `Build.cs` although the file uses `__bridge_transfer` (compile or leak: *unverified*); the completion handler nils `GSession` with no identity check and the globals are touched off the main thread, so a cancelled older session can null the new one and hang a login; macOS Keychain lacks `kSecUseDataProtectionKeychain`; `stringWithUTF8String` of invalid UTF-8 returns nil into a dictionary literal (throws). | reported |

### Low

- **Wallet** typed-data chain pin applies only when `chainId` is present and non-zero; the final signature is still bound to wallet and chain through `SubDigestHash`, so no cross-chain replay. (`Wallet.cpp:877`)
- **Wallet** `int256` accepts values at or above 2^255 as negative (`U256::FitsInt(256)` is vacuous). The relayer should reject the mismatch. **checked**
- **Wallet** the in-game summary shortens long calldata to the first and last 50 characters (`Wallet.cpp:659`) although the header says "show all"; a crafted multicall can hide a call.
- **Wallet** `personal_sign "0x00"` signs the empty string (leading zeros stripped after the non-empty check). **checked**
- **Wallet** the user is not re-pinned between guardian, TEE and relayer steps; a session switch during the 300 s hosted wait is caught only server-side. The returned tx hash, the packed signature and `counterfactual_address` are not checked locally (no secp256k1, see item 4).
- **Wallet** `Configure()`/`Deinitialize()` silence in-flight requests; a Blueprint async action registered at that moment never completes.
- **Wallet** `Api`/`Tee`/`Passport` overrides need only `https://`; a hostile `Api` host can answer "no confirmation required". Settings live in an editable ini.
- **Audience** `NaN`/`Inf` (`TrackResource`, `TrackJson` `1e999`) serialise as `nan`/`inf`, the server answers 400 and the whole batch of up to 100 events is dropped (`Value.cpp:299`, `Transport.cpp:165`). **checked**
- **Audience** `Retry-After` up to 365 days on 408/429 mutes sending until restart (`Transport.cpp:63`). **checked**
- **Audience** a 2xx with any body deletes the batch (captive portal); `BaseUrl` accepts `http://`; strings are only truncated at top level and `Truncate` ignores continuation bytes; the disk cap counts files, not bytes; the fixed `.tmp` name is never cleaned and survives erase; queue and identity files are plaintext with default permissions and the Android `Saved/` location and `allowBackup` are *unverified*; email identifiers are sent unhashed; `Identify` failures put the user id into logged error text; `AD_ID` is declared whenever attribution is enabled.
- **Auth** `PassportBrowser.java:37`: `ActivityNotFoundException` from `launchUrl` (no browser) is thrown outside the try/catch on the UI thread and crashes the app; the static `game` Activity is captured once (leak, abandon detection stops after recreation). **checked**
- **Auth** `PassportRedirectActivity` is exported and accepts any intent; the https filter has no path restriction.
- **Auth** `PassportKeystore.java:40`: any `getKey` exception, even transient, is treated as an invalidated key and the key (and stored refresh token) is regenerated.
- **Auth** an Android redirect that arrives when no subsystem exists is consumed and dropped (`AndroidPlatform.cpp:57`, `Subsystem.cpp:351`).
- **Auth** Windows: `SetReuseAddr(false)` is not `SO_EXCLUSIVEADDRUSE`; eight idle loopback connections every 5 s block real redirects; the token store is under `ProjectSavedDir` (shared across Windows users of one install) with a fixed `.tmp` name.
- **Auth** protocol-handler registration has no deny-list for schemes such as `file` or `ms-settings`, the Linux `Exec=` line does not escape `%`, `$` or backticks, and spool files use the default umask. Only active with `bRegisterProtocolHandler`.
- **Auth** no `nonce` is sent or checked, `iss` is compared case-insensitively, and there is no RFC 9207 `iss` check on the authorization response; acceptable with code flow, PKCE and TLS. A device-poll success after cancel is dropped without revoking its refresh token (`Auth.cpp:424`). `Logout` reports success when the revoke failed (documented).
- **Auth** Linux Secret Service items have no per-app ACL; a locked keyring blocks the game thread; a JNI local reference is not released per Keystore call (*unverified*).
- **All** `Value::Set` is O(n²) and HTTP bodies are uncapped; only a hostile server benefits.

### Re-checked and found sound

Wallet: the browser URL is always the pinned `passport_domain` plus a fixed path with percent-encoding, so no injection or open redirect; the raw JSON-RPC surface is an exact-match allow-list and signing methods always run the guardian flow; ABI encoding offsets, the batch digest, the `SubDigestHash` scheme, nonce packing, U256 arithmetic, UTF-8 validation, checksum and Keccak-256 parameters read correctly; guardian body, signed batch and summary come from the same objects. Auth: PKCE, state and its constant-time compare, the loopback parser, `gen`/`device_id` isolation of flows, Keystore AES-GCM with AAD, no secrets in logs. Audience: advertising ids, install referrer and click ids are Full-only (IDFA also needs ATT, GAID respects LAT); no exported components in the Android additions; the publishable key is never logged or persisted; JSON depth limit, strict integers and surrogate checks; no path traversal in the queue.

### Suggested order of work

1. Wallet #11: fail closed when hosted is enabled and the id is missing, and do not install the in-game handler.
2. Audience #12/#13: purge or re-gate queued events on a consent downgrade; make the Windows write replace-in-place and surface a failed `Save`.
3. Auth #15 and #16: keep the rotated token across a `gen` bump; bound the heartbeat from below and return "alive" only when the spool write succeeded.
4. The Low items above that are one-line fixes (NaN/Inf, `Retry-After` cap, Java `ActivityNotFoundException`).
