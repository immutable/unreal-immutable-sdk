# Immutable Audience for Unreal Engine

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
| `None` | Nothing. The anonymous and device ids are deleted. |
| `Anonymous` | Events with an anonymous id and a device id. |
| `Full` | Also the user id after `Identify`. |

Events captured before a downgrade keep the level they were captured at and are still sent.
Mobile attribution (ATT, SKAdNetwork, GAID, install referrer) and desktop/console attribution
are not in this release.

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
