# Security review: Auth and Wallet plugins

Reviewer: Claude (Sonnet 5.5), a read-through of the sources on `feat/unreal-sdk-v2`, not an independent audit. Read in full: `Auth.cpp`, `Url.cpp`, `Jwt.cpp`, `Crypto.cpp`, `Wallet.cpp`, the Unreal ports, the loopback listener, the new desktop redirect spool, the Android UPL and Java, the Apple and Linux stores. Read in part: `Eth.cpp` (address, hex and integer parsing only), `Value.cpp` (depth limit only). **Not reviewed:** EIP-712 hashing, ABI encoding and the signature packing in `Eth.cpp` beyond the parsers (they have golden-vector tests; an external review should cover them), the Keccak/XKCP sources, `ApplePlatform.mm` line by line. Nothing here was run in an engine, so every finding about Unreal glue is from reading the code.

An external review of Wallet is still required before real money flows (see `Plugins/ImmutableWallet/README.md`).

## Fixed in this review

| # | Finding | Fix |
|---|---|---|
| 1 | Wallet: the chain id came from the RPC unchecked. A wrong or hijacked `rpc_url` could get the player to sign digests (and send guardian and relayer requests) for another chain. | `WalletConfig::expected_chain_id`, set by `Mainnet()` and `Testnet()`; mismatch fails before any signing. Test added. |
| 3 | Wallet: no confirmation outside the game process (a compromised game could answer its own dialog). | Hosted confirmation: Passport's page in the system browser, polled via the guardian, plus the relayer's own server-side check (opt-in; unverified against the live pages). |
| 4 | Wallet: the relayer's fee was uncapped. | `MaxFeeWei`. |
| 2 | Wallet: the confirmation callback carried only `is_transaction`, so a dialog could not show what the player was approving, and a confirmation without details protects nothing. | `ConfirmationRequest::summary` and the Blueprint delegate's `Summary` hold every call (target, value, data, including the relayer fee), or the message or typed data. |

## Open, in order of concern

**Medium**
1. **The in-game confirmation is not a security boundary** (known, documented); hosted confirmation (above) is, once enabled and verified. The game draws the dialog and answers it, and any code in the game process can call `SendTransaction` when the guardian does not ask for confirmation. Only a confirmation outside the game process fixes this (see "hosted confirmation page" in the README). Also note `WalletRequest` exposes the whole JSON-RPC surface to Blueprint and any plugin.
2. **The relayer sets the fee (now optionally capped by `MaxFeeWei`, default off).** `tokenPrice` and `recipientAddress` from `im_getFeeOptions` go into the signed batch with no cap. The guardian evaluates the batch including the fee, so Immutable's own policy is the control; a compromised relayer plus a permissive guardian could drain the fee token. Defence in depth: a `max_fee_wei` setting. Not built (it needs a sensible default per environment from the backend team).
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
