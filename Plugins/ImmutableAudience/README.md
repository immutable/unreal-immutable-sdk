# Immutable Audience for Unreal Engine

Supports Unreal Engine 5.0 to 5.8 (5.0 to 5.4 is unverified: never compiled). Dependency versions: [docs/supported-versions.md](../../docs/supported-versions.md).

> **Status:** alpha. APIs and behaviour may change between releases.

Analytics and attribution for [Immutable Audience](https://docs.immutable.com/docs/products/audience).
Native C++ over HTTPS: no embedded browser, no Passport dependency.

## Install

Copy `Plugins/ImmutableAudience` into your project's `Plugins/` folder (or use a release zip),
then enable **Immutable Audience** in Edit > Plugins. A C++ project is not required.

## Set up

1. Project Settings > Plugins > **Immutable Audience**.
2. Paste your **Publishable Key**. Set **Default Consent** (`None` until the player agrees,
   unless your legal basis allows more) and **Distribution Platform** (`steam`, `epic`, ...).
3. Leave **Auto Init** on. The SDK starts with the game instance.

Consent the player has already chosen is saved and wins over **Default Consent**.

## Use

Blueprint: *Get Game Instance Subsystem* (class **Immutable Audience Subsystem**), then
**Track**, **Track Purchase**, **Identify**, **Set Consent**, and so on.

C++:

```cpp
#include "ImmutableAudienceSubsystem.h"

UImmutableAudienceSubsystem* Audience = GetGameInstance()->GetSubsystem<UImmutableAudienceSubsystem>();

Audience->SetConsent(EImmutableConsentLevel::Anonymous);   // after your consent screen
Audience->TrackPurchase(TEXT("USD"), TEXT("9.99"), TEXT("sword_01"), TEXT("Sword"), 1, TEXT(""));
Audience->TrackJson(TEXT("level_complete"), TEXT("{\"level\":3,\"won\":true}"));
Audience->Identify(TEXT("76561198000000000"), EImmutableIdentityType::Steam, {});   // needs Full consent
```

The SDK sends `session_start`, `session_heartbeat`, `session_end`, `game_launch`, and
`first_launch` / `app_updated` by itself.

## Consent

| Level | What is sent |
| --- | --- |
| `None` | Nothing. The anonymous and device IDs are deleted. |
| `Anonymous` | Events with an anonymous ID and a device ID. |
| `Full` | Also the user ID after `Identify`. |

Events captured before a downgrade keep the level they were captured at and are still sent.
Mobile attribution is off by default. Turn on `Enable Mobile Attribution` in Project Settings to send the
same data as the Unity SDK, with the same consent rules:

| Data | None | Anonymous | Full |
| --- | --- | --- | --- |
| `att_status` and `skan_registered` on `game_launch` (iOS) | no | yes | yes |
| `idfa` on `game_launch` (iOS, ATT authorized) | no | no | yes |
| `gaid`, `gaid_limit_ad_tracking` on `game_launch` (Android) | no | no | yes, from the second launch |
| `install_referrer_received` (Android), once per install | no | no | yes, usually from the second launch |
| `tracking_authorization_changed` (iOS) | no | yes, without `idfa` | yes, with `idfa` |

Below Full the SDK never asks the OS for an advertising ID. The SDK never shows the ATT prompt; call
`NotifyTrackingAuthorizationChanged` after yours resolves. On Android this adds the `AD_ID` permission and the
Play Install Referrer and advertising-ID libraries. The consent logic is tested in the engine-free core;
the iOS and Android providers have not been compiled in an engine, and the iOS branch has not been compiled at all
(no iOS SDK on the author's machine). Desktop and console have no advertising ID, install referrer or prompt, so there is nothing to collect there. What exists instead: with `Capture Deep Links` on, desktop launch arguments such as `-utm_source=newsletter` are read (allow-listed names only, every other argument is dropped) and sent as `deep_link_opened`; and on PlayStation 5, Xbox and Switch builds the distribution platform defaults to `playstation`, `xbox` or `switch` (new values, pending backend confirmation). The console branch relies on the engine's platform macros, needs that platform's private engine support, and has not been compiled by anyone.

## Revenue validation

`TrackPurchase` is self-reported and can be forged. For revenue the backend can trust, see [docs/revenue-validation.md](../../docs/revenue-validation.md). In short: start with `TrackPurchaseWithProof`, which sends the store's transaction ID or token for the backend to check with the store (Steam and Epic can only do this). Later, a game can also call `GetPurchaseAccountId` and pass the result to the store as the buyer's account token, so the backend can join App Store and Google Play server notifications to the player. The proof IDs are dropped below Full consent. **Every new field name is pending backend confirmation and the backend half does not exist yet.**

## Delete my data, deep links

- `EraseAndStop` sets consent to None (the backend is told), deletes the identifiers and drops every unsent event. Call `Flush` first to keep queued events.
- `HandleDeepLink(Url)` sends `deep_link_opened` with only allow-listed campaign parameters: UTM at Anonymous and Full, ad-network click IDs (`gclid`, `fbclid`, ...) at Full. It never sends the URL, which can hold secrets (the Passport sign-in redirect carries an authorization code). Nothing is sent when no allowed parameter is present. Forward the links your game receives, or turn on `Capture Deep Links` (off by default): it forwards a command-line URL (desktop protocol handlers, cold start only), iOS open-URL events, and on Android the launch intent through an injected `GameActivity` hook. Warm Android links delivered with `onNewIntent` may be missed, and on iOS versions that use the scene lifecycle warm links may not reach the engine delegate. None of this has been compiled in an engine. Your app must register its own URL scheme. The event name is pending backend confirmation.
- Event properties: `Track` takes string values only. Use `TrackJson` for numbers and booleans.
- `AttWaitSeconds` (iOS, with attribution on) holds `game_launch` while the ATT prompt is unanswered so it can carry the answer, up to that many seconds.

## Distribution platform and Steam

If `DistributionPlatform` is not set, the SDK detects `epic` (the Epic Games Store launcher passes `-EpicPortal`, `-epicapp=` or `-epicenv=`) or `steam` (the Steam online subsystem is running), like the Unity SDK; Epic wins if both are present. At Full consent it also identifies the signed-in Steam user with `Identify`. Neither has been compiled in an engine.

`RequestTrackingAuthorization` (iOS 14+) shows Apple's prompt, reports the answer on `OnTrackingPromptResult` and sends `tracking_authorization_changed`. Your Info.plist needs `NSUserTrackingUsageDescription`. The SDK never shows the prompt itself.

## Behaviour to know

- Events are buffered, written to `Saved/imtbl_audience/queue/`, and sent every 5 seconds
  (20 per request). Offline, they stay on disk (up to 30 days) and go out later.
- On exit the SDK persists what is queued; it is sent on the next launch. Call **Flush** earlier
  if you need it sooner.
- Failures that are not your fault (rejected batch, offline) arrive on **On Error** and in the log
  (`LogImmutableAudience`). Argument mistakes make the call return `false` and log a warning.
- Everything runs on the game thread. Call the subsystem from the game thread.

## Layout

```
Source/ImmutableAudienceCore/   Engine-free C++17: consent, identity, sessions, queue, retry.
                                Tested without Unreal (see /Tests).
Source/ImmutableAudience/       Unreal glue: subsystem, FHttp / file adapters, project settings.
```
