# Immutable Auth (native)

Supports Unreal Engine 5.5 to 5.8. The Linux editor build and the in-engine tests pass on 5.5 and 5.8 in CI; nothing else has been compiled in an engine. Dependency versions: [docs/supported-versions.md](../../docs/supported-versions.md).

Immutable Passport sign-in for Unreal, native, with no webview. **Work in progress: not usable yet.** This replaces the v1 JS-bridge plugin, which is gone from this branch; v1 stays at its last release tag.

Three plugins, pick what you need: **ImmutableAudience** (analytics), **ImmutableAuth** (this one: sign-in), **ImmutableWallet** (zkEVM wallet; needs Auth). Auth and Audience also need the small **ImmutableCommon** plugin (shared JSON value; no API), so ship it with them. Plan, design and open questions: [docs/native-passport-scope.md](../../docs/native-passport-scope.md).

## Blueprint and C++ calling styles

Blueprint: the async nodes `Immutable Login`, `Immutable Login With Device Code`, `Immutable Restore Session` and `Immutable Logout` give Success and Failed exec pins, and Failed carries an `EImmutableAuthError` (`Cancelled`, `Network`, `SessionExpired`, ...). C++: bind the subsystem's `OnLoginComplete` / `OnUserReady` / `OnLogoutComplete`, or use `GetTokens` for the ID and access tokens (tokens are kept out of Blueprint and delegates on purpose). None of this has been compiled in an engine.

`UImmutableAuthSubsystem` is not created on dedicated servers or in commandlets. With Project Settings > Immutable Auth > Auto Initialize off, call `Configure` yourself with values from your own config.

## What exists

`ImmutableAuthCore` is an engine-free C++17 core. Everything below is tested against fakes, **not** against the real Immutable services, and not in an engine.

### Sign-in

- Authorization Code + PKCE (S256) login in the system browser, with strict redirect parsing, constant-time `state` check, single-use codes, and a login timeout.
- Token exchange, ID token checks (`iss`, `aud`, `exp` with 300 s leeway, `sub`), single-flight refresh with rotation, logout with best-effort revoke.
- Only the refresh token is persisted, and only through `ISecureStore`, keyed per client ID and auth domain. Access and ID tokens stay in memory. A failed secure write fails the login rather than falling back.
- A refresh that fails with `invalid_grant` ends the session. Network errors, 5xx and 429 keep it. A rotated refresh token is kept even when the ID token it came with is rejected.
- A forged or malformed redirect cannot cancel a login in progress; a login superseded by logout has its token revoked.

## Unreal module (`ImmutableAuth`)

`UImmutableAuthSubsystem` (Blueprint):

- Sign-in: `Login`, `LoginWithDeviceCode`, `HandleRedirect`, `CancelLogin`, `RequestUser`, `Logout(bEndBrowserSession)`; `OnLoginComplete` / `OnUserReady` / `OnLogoutComplete` / `OnDeviceCodeReady`.
- C++ only: `GetTokens`, `OnSessionChanged`, and `GetTokenSource` / `GetHttp` / `GetScheduler` for the Wallet plugin. The wallet depends on the small `ITokenSource` interface (`ImmutableAuthCore/TokenSource.h`), not on the login code.

Settings under Project Settings > Immutable Auth: client ID, redirect URI, logout redirect URI, optional auth domain, Android redirect scheme and host (build-time).

Tests: `sh Tests/passport/run_local.sh` (the Auth and Wallet cores together), or CMake (`cmake -S Tests/passport -B build -G Ninja && cmake --build build && ctest --test-dir build`; verified on macOS). Clean under ASan and UBSan. `Tools/passport-harness` runs the real core from a terminal against the live **sandbox** services.

No crypto is hand-rolled. SHA-256 and random bytes come from the platform:

| | SHA-256 | Random | Secure store |
|---|---|---|---|
| Mac, iOS | CommonCrypto | `SecRandomCopyBytes` | Keychain (`AfterFirstUnlockThisDeviceOnly`). Exercised on macOS with a standalone harness: set, overwrite, get, erase all work. |
| Windows | BCrypt | `BCryptGenRandom` | DPAPI blob in `Saved/`. Unverified. |
| Android | engine OpenSSL | OpenSSL `RAND_bytes` | Android Keystore: a non-exportable AES-256-GCM key (StrongBox when available) encrypts the token; ciphertext in app-private prefs. **Written, never compiled or run.** |
| Linux | engine OpenSSL | OpenSSL `RAND_bytes` | Secret Service (GNOME Keyring, KWallet) through libsecret, loaded with `dlopen`. **Written, compiled in CI, never run against a real keyring.** With no libsecret or no running service it fails closed, so login fails rather than store the token unprotected. |

The only other SHA-256 in the repository is a test-only reference in `Tests/passport/test_sha256.h`, checked against FIPS 180-4 vectors.

## Sign-in redirect, by platform

The redirect URI (Project Settings > Immutable Passport) must be registered for the client with Immutable. The auth server's policy on each kind below is still open question 1 in the scope doc: **none of these has been tried against the real auth server.**

| Platform | Redirect URI | How it returns |
| --- | --- | --- |
| iOS, Mac | `mygame://callback`, or `https://example.com/callback` (iOS 17.4 / macOS 14.4 and later) | `ASWebAuthenticationSession`. The https form needs your app's Associated Domains entitlement to list `webcredentials:example.com` and the domain to serve a matching `apple-app-site-association`: both are yours to set up (my understanding of Apple's requirement; verify against Apple's docs). A custom scheme can be claimed by another app; PKCE and the `state` check make a stolen redirect useless, but prefer https. |
| Android | custom scheme, or an https App Link (set `AndroidRedirectHost`, host `assetlinks.json`) | `PassportRedirectActivity` |
| Windows, Linux | `http://127.0.0.1:<port>/callback`, or a custom scheme `mygame://callback` (below) | A one-shot listener on 127.0.0.1 (RFC 8252 section 7.3). The port is fixed and must be registered, because ephemeral ports are not supported; use `127.0.0.1`; `localhost` is rejected (it may resolve to IPv6). Loopback only, no address reuse, exact path, Host header checked, 8 KiB and 5 s per connection; stops when the login finishes, is cancelled or after 10 minutes (then `OnLoginComplete(false)`). If the port is taken, `Login` fails with that reason. The custom-scheme form needs the OS to start the game for `mygame://` links (see Custom scheme on Windows and Linux). Any other redirect URI is refused by `Login`. |

## Logout

`Logout()` clears the local session and revokes the refresh token. `Logout(true)` also opens Immutable's logout page in the system browser (returning to `LogoutRedirectUri` if set), so the next `Login` asks for credentials again. `OnLogoutComplete` reports the local logout only. Whether the browser step ends the single sign-on session server-side is unconfirmed.

## Consoles and other platforms without a browser redirect

`LoginWithDeviceCode` runs the OAuth device authorization grant (RFC 8628): `OnDeviceCodeReady` gives you a code and a URL to show (or a QR of the complete URL), the player approves on a phone or PC, and `OnLoginComplete` fires. The engine-free core implements and tests it (polling, `slow_down`, expiry, cancel). **The auth server implements it per client: the client needs `enable_device_code_grant_type` set (ask Immutable), and that is not confirmed for any production client.** If it does not, `OnLoginComplete(false)` carries the server's error.

Console builds are **not verified**: nothing here has been compiled for PS5, Xbox or Switch, and their SDKs are under NDA. What exists: the device flow; the Audience distribution-platform defaults; and `ImmutableAuthPlatform::RegisterSecureStore` (`ImmutableAuthPlatformHooks.h`), which lets your console module supply the encrypted token store from the platform's save-data API. With no store registered, login fails closed. Random bytes and SHA-256 use the engine's OpenSSL, which a platform may not ship: if not, those two need a port too.

## What does not exist yet

- Compiling and running either module in an engine (none is installed here). Engine API usage, the OpenSSL include on Android/Linux, the XKCP C files under UBT and MSVC, and the Windows code are untested.
- Anything against the real services. Endpoints and request shapes are taken from `ts-immutable-sdk`; whether the Magic TEE accepts non-browser callers, and what the relayer and guardian do with native clients, is open question 3 in the scope doc.
- **External security review.** This is wallet code that moves money; it must not ship before one.
- Android has never been compiled in an engine: the UPL and the JNI glue are unverified. The Java (Keystore, Custom Tab, redirect activity, dismissal watcher) compiles against android-all 14 and androidx.browser 1.8.0 but has never run. A player who closes the Custom Tab (or returns to the game without a redirect for 1.5 s) cancels the login: `OnLoginComplete(false)`.
- Redirect capture: Android has it (a redirect activity registered from `AndroidRedirectScheme` / `AndroidRedirectHost` in settings, feeding `HandleRedirect`; set the host for a verified HTTPS App Link, which beats a custom scheme that another app can claim). iOS and Mac sign in with `ASWebAuthenticationSession` and a custom-scheme redirect URI: the system hands the URL back, so no deep-link code is needed, and dismissing the sheet cancels the login. The Objective-C++ compiles against the macOS SDK; the iOS branch and the engine integration are unbuilt, and it has never run. Universal Links (an HTTPS callback) are not built. On Windows and Linux use the loopback redirect or the custom scheme below.
- Consoles (milestone M3).

## Custom scheme on Windows and Linux

Set `RedirectUri` to `mygame://callback` (registered for the client). The OS starts the game with the redirect URL as an argument. If the game is already running, that second process writes the URL to `Saved/ImmutableAuth/redirect/` and exits at module startup; the running game polls the directory every 0.5 s (it also keeps a heartbeat file there) and completes the login. On a cold start the game finds the URL itself and finishes the persisted login. Files over 4 KiB or older than 10 minutes are dropped.

- Registration is the installer's job. For development, turn on `Register Protocol Handler` in settings: Windows writes `HKCU\Software\Classes\<scheme>` (no admin), Linux writes `~/.local/share/applications/immutable-auth-<scheme>.desktop` and runs `xdg-mime default`. Never in the editor.
- Games that call `Configure` at runtime get the same behaviour; only the second-instance exit at module startup needs the redirect URI in settings.
- Security: a custom scheme can be claimed by another app, and any local process of the same user can write the spool; PKCE and the `state` check make a stolen or injected redirect useless. Windows passes the URL on a command line as `"exe" "%1"`: a browser that does not percent-encode `"` in a link could let a web page add engine arguments, which the plugin cannot filter because the engine parses them first. Prefer the loopback redirect where you can.
- Unverified: none of this has been compiled or run on Windows or Linux, the second-instance hand-off included. A crashed game looks alive for 5 s, so a link opened then is lost and the player retries.
