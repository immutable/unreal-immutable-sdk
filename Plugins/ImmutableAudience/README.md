# Immutable Audience for Unreal Engine

Written for Unreal Engine 5.5 to 5.8. CI builds the plugin and runs its tests on Linux with 5.5 and 5.8, and on Windows and Mac with 5.5 and 5.8 (self-hosted runners; pull requests run 5.5, the weekly and manual runs add 5.8). iOS, Android and consoles are not built by CI.

> **Status:** alpha. APIs and behaviour may change between releases.

Analytics and attribution for [Immutable Audience](https://docs.immutable.com/docs/products/audience).
Native C++ over HTTPS: no embedded browser, no Passport dependency.

## Install

Audience is one plugin in one folder. Install it from the release ZIP:

1. Download `ImmutableAudience-X.Y.Z.zip` from the [Releases page](https://github.com/immutable/unreal-immutable-sdk/releases)
   (the releases tagged `audience/vX.Y.Z`). Use the attached ZIP, not `Source code (zip)`: that is the whole repository
   with the v1 plugin at its root, and Unreal does not load Audience from it.
2. Unzip it into your game's `Plugins/` folder, so you get `Plugins/ImmutableAudience`.
3. Open your project and enable **Immutable Audience** in Edit > Plugins.
4. For C++, add `"ImmutableAudience"` to `PublicDependencyModuleNames` in your game module's `Build.cs`.

The plugin is source only, so Unreal builds it with your project. You need the platform's C++ toolchain
(Visual Studio on Windows, Xcode on Mac), even for a Blueprint project. The first Audience release is not published yet.

### Cloning is not supported

Do not clone this repository into `Plugins/` to get Audience. Unreal does not look for plugins below a folder that
already holds a `.uplugin` file, and this repository has the v1 plugin at its root, so a clone shows Unreal only v1.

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

The SDK sends `session_start`, `session_heartbeat`, `session_end`, `game_launch`,
`first_launch` / `app_updated` and `scene_loaded` / `scene_unloaded` by itself. `button_clicked` is off until you switch
it on. See [Automatic events](#automatic-events).

`TrackMilestoneReached(Name)` sends the property `milestone_name` (not `name`, which the backend would read as the
player's name), as the Unity and TypeScript SDKs do. The same applies to `Track("milestone_reached", ...)`: it must
carry `milestone_name`.

## Start, stop, flush and the signed-in user

All of these are on the subsystem, in C++ and Blueprint.

| Call | What it does | Compared with Unity |
| --- | --- | --- |
| `Shutdown` | Ends the session and saves unsent events to disk. `Init` works again afterwards, in the same run, with a clean state. | Unity's `Shutdown` also does a final blocking send. Unreal cannot block the game thread, so call `FlushAsync` first and `Shutdown` from its callback to send them now. |
| `Flush` | Sends everything queued, with no result. | Same as before. |
| `FlushAsync` | Sends everything queued, then calls you back once, on the game thread, with `bSuccess` and an `Error` text. Blueprint gets a **Flush Async** node with an **On Complete** pin. C++ takes the same delegate or a lambda. | Unity's `FlushAsync` returns a task and reports failures only on the error callback. Unreal also gives the result to the caller. |
| `GetQueueSize` | The number of unsent events, in memory and on disk. 0 before `Init` and after `Shutdown`. It counts the queue files on each call, so do not call it every frame. | Same as Unity's `QueueSize`. |
| `GetAnonymousId`, `GetDeviceId` | The anonymous ID and the device ID of this device. Empty at consent `None`, before `Init` and after `Shutdown`. `Reset` replaces the anonymous ID; the device ID survives it. | Same as Unity's `AnonymousId` and `DeviceId`. |
| `GetUserId`, `GetCurrentIdentityType` | The user from the last `Identify`. Empty, or `false` for the type, after `Reset`, below Full consent and before `Init`. | Same as Unity's `UserId` and `CurrentIdentityType`. |
| `TrackAchievementUnlocked(Id, Name, Type)` | `Type` is optional: `None` sends only the ID and name. Otherwise `achievement_type` is `onboarding`, `progression`, `mastery`, `social` or `collection`. | Same values as Unity's `AchievementType`. |

`FlushAsync` says `bSuccess = false` when events were left queued (offline, a server error, or waiting out a retry), when a
batch was rejected (some or all of it), when the SDK was shut down before the send finished, and when it is not running.
Events the server could not take stay queued and are retried. Events it rejected are dropped, and the error says so. The
callback can run before `FlushAsync` returns, for example when nothing is queued. If you send again from the callback after
a failure, wait a few seconds first, or a send that keeps failing will loop.

## Automatic events

Each group has its own switch, a cap per session and a share of sessions that send it. They are in Project Settings >
Plugins > Immutable Audience > Automatic Events. Names and defaults match the Unity SDK.

| Group | Events | Default | Max per session | Consent needed |
| --- | --- | --- | --- | --- |
| Level events | `scene_loaded` (`scene_name`, `load_mode`, `previous_scene_name`), `scene_unloaded` (`scene_name`, `load_mode`) | on | 50, both events together | Anonymous |
| First launch | `first_launch` | on | 1 | Anonymous |
| App updated | `app_updated` (`previous_version`, `version`) | on | 1 | Anonymous |
| Button clicks | `button_clicked` (`element_id`, `element_type`, `scene_name`) | **off** | 50 | Anonymous |

- **Sample rate** (0 to 1, default 1) is the share of sessions that send the group. It is decided once per session, so a
  sampled session keeps its whole journey. Leave it at 1 for first launch and app updated: a player sampled out never
  sends them later. The count starts again in each new session. A cap of 0 sends nothing from the group.
- `first_launch` and `app_updated` are decided at `Init` and held until consent allows them. Level events and button clicks
  are not held: below Anonymous they are dropped, and a map seen without consent is never reported later.
- **Level events.** A map load sends `scene_loaded` with `load_mode` `single`, plus `previous_scene_name` once there is a
  previous map. A streamed-in sublevel sends `scene_loaded` with `additive`, and its removal sends `scene_unloaded`, but
  only for a sublevel whose load was reported, so every unload has a matching load. Loading a new map forgets the old
  map's sublevels without sending `scene_unloaded` for them. World Partition cells and Level Instances are not reported:
  they stream in and out as the player moves. Maps loaded before the SDK started are not reported but still become the
  previous map. Sublevels that load as part of a map load are not reported, only ones streamed in after it. In Play In
  Editor the map you press Play on is not announced by the editor, so it is not reported, and neither are its sublevels.
  Maps you travel to afterwards are. Names are sent as they are: do not put player data in map
  names.
- **Button clicks.** The SDK listens to each UMG button's own `OnClicked` event, so a mouse click, a finger tap, Enter or
  Space and the gamepad accept button all count, once each, and the button's own Click Method, Touch Method and Press
  Method settings decide when the click happens. It sends the widget name as `element_id`, never the label, with
  `element_type` `button` and `scene_name` set to the current map (left out when there is none). Each time the button
  fires `OnClicked` counts as one click, so a double click or a disabled button counts as the button itself treats it. It
  works in Shipping builds. For a CommonUI button the name is the one the CommonUI button widget has. Name your buttons: a generic name says nothing, and a
  name such as `BuyDragonSwordButton` can reveal unreleased content.
  - **Menus made while the game runs** count too. Buttons are found by a scan ten times a second, once their widget is
    built, so a tap in the first tenth of a second after that is missed.
  - **Not counted:** buttons written in plain Slate, and other widgets such as checkboxes. A click your own code sends by
    calling a button's `OnClicked` counts like any other.
  - **Not tried:** the in-engine tests press a button by calling its widget directly, for the mouse, a finger, Enter and the
    gamepad. The capture has not been run in a game with a window, on a phone or tablet, on a Windows touchscreen, or on a
    CommonUI button.
  - With several Play In Editor clients, each client counts only the clicks in its own window.
- **Duplicate warning.** If your game calls `Track` with one of these names while its group is on, the SDK logs one warning
  per name in `LogImmutableAudience` and still sends your event, so both arrive. Remove your call or switch the group off.
  The same one-time warning covers the names the SDK always sends and you cannot switch off: `game_launch`,
  `session_start`, `session_end`, `session_heartbeat`, `tracking_authorization_changed` and `install_referrer_received`.

The backend accepts `surface` `unreal`, any library name and any consent source. `scene_loaded`, `scene_unloaded` and
`button_clicked` are not standard events, so it takes any properties for them. This was read from the backend's validation
code. A Windows run reached the dev backend with `surface` `unreal` and the library name `com.immutable.audience`; the
rule for the three non-standard events has not been checked with a live send.

## Where it runs

The subsystem is not created for dedicated servers or commandlets, and not in the editor or Play In Editor unless
**Enable In Editor** (`bEnableInEditor`, default off) is on in Project Settings. Where it is not created,
`GetSubsystem<UImmutableAudienceSubsystem>()` returns null: null-check it in C++ code that also runs in the editor. With
Enable In Editor on, every PIE client gets its own queue, identity and consent files under
`Saved/ImmutableAudiencePIE/<instance>/`, so two PIE clients never share state. A packaged game, `-game` and standalone
launches are unaffected. When Enable In Editor is on, events from the editor and Play In Editor are marked as test traffic
automatically. CI compiles this on Linux with 5.5 and 5.8, and on Windows and Mac with 5.5 and 5.8 (self-hosted runners; 5.8 only on the weekly and manual runs). Enable In Editor and PIE have not been run in CI.

## Session lifecycle

- Desktop: losing focus pauses the session and regaining it resumes. Mobile: going to the background pauses and
  foreground resumes (mobile focus events also fire for the keyboard and notifications, so they are not used).
- A pause longer than 30 seconds ends the session on resume and starts a new one. 30 is the Unity SDK's value, so the
  same player behaviour gives the same session counts. It is fixed, not a setting.
- On mobile, going to the background writes every buffered event to disk and starts a send straight away: iOS and
  Android can kill a backgrounded app without calling any terminate hook, so the SDK does not rely on one. Events
  that did not finish sending stay on disk for the next launch.

## Consent

| Level | What is sent |
| --- | --- |
| `None` | Nothing. The anonymous and device IDs are deleted. |
| `Anonymous` | Events with an anonymous ID and a device ID. |
| `Full` | Also the user ID after `Identify`. |

Events captured before a downgrade keep the level they were captured at and are still sent.

**The consent change reaches the backend even offline.** Every consent change is sent as a `PUT` to
`/v1/audience/tracking-consent`. Until the backend acknowledges it, the request is kept as a file under
`Saved/imtbl_audience/consent_sync/` and is resumed at the next `Init`, in order, so an opt-out or `EraseAndStop`
made offline, or just before the app was killed, is still delivered. The file holds exactly the request body
(`status`, `source`, and the anonymous ID the change applies to, which the backend needs for its audit trail) and
nothing else; it is deleted on success, and dropped after 30 days. Network errors, 408, 429 and 5xx are retried
while the app runs (Retry-After if given, else 1 s doubling to 5 min, +-25%) and again at the next launch; other 4xx
are reported on `OnError` and dropped. `EraseAndStop` still deletes the identifiers and every queued event. What it
leaves, on purpose or not, is listed under "Delete my data".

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
`NotifyTrackingAuthorizationChanged` after yours resolves. iOS studios: there is no call for SKAdNetwork, and the Unity SDK
has none either. The plugin registers by itself, but that code has never been built or run. On Android this adds the `AD_ID` permission and the
Play Install Referrer and advertising-ID libraries. The consent logic is tested in the engine-free core;
the iOS and Android providers have not been compiled in an engine, and the iOS branch has not been compiled at all
(no iOS SDK on the author's machine). Desktop and console have no advertising ID, install referrer or prompt, so there is nothing to collect there. What exists instead: on PlayStation 5, Xbox and Switch builds the distribution platform defaults to `playstation`, `xbox` or `switch` (new values; the backend reads the platform as a plain string). The console branch relies on the engine's platform macros, needs that platform's private engine support, and has not been compiled by anyone.

## Delete my data, event properties, ATT wait

- `EraseAndStop` sets consent to None (the backend is told when the level changes), deletes the identifiers and drops every unsent event. Call `Flush` first to keep queued events. The saved None stays so the player remains opted out at the next launch. Call it while the SDK is running: before `Init`, and after `Shutdown`, it does nothing and reports nothing (the Unity SDK behaves the same).
- Event properties: `Track` takes string values only. Use `TrackJson` for numbers and booleans.
- `AttWaitSeconds` (iOS, with attribution on) holds `game_launch` while the ATT prompt is unanswered so it can carry the answer, up to that many seconds.

What `EraseAndStop` does to each file the SDK keeps under `Saved/imtbl_audience/`:

| File | After `EraseAndStop` |
| - | - |
| `identity` | Deleted, with any unfinished `identity.tmp`. If the OS refuses (a locked file, say), a warning is logged and the IDs stay on disk and are used again if consent is raised. |
| `queue/` | Every event file and unfinished write deleted. A batch already on its way to the server cannot be recalled. |
| `consent` | Holds None. If the disk refuses that write, the file is deleted instead, so an older and more permissive level cannot come back, and `OnError` reports `ConsentPersistFailed`. The next launch then uses **Default Consent**. |
| `consent_sync/` | Kept on purpose. The pending None call stays until the backend accepts it, and its file holds the anonymous ID. It is dropped after 30 days or when the backend rejects it for good. An unfinished write left there is deleted at the next `Init`. |
| `att_status` | Deleted (iOS, with attribution on). |
| `app_version` | Kept. It is the game's version number and says nothing about the player. |
| `skan_registered` (iOS), `install_referrer_sent` (Android) | May be left. Each is a flag holding `1`, with no player data, that stops the SKAdNetwork registration or the install referrer event from repeating. |
| Android `gaid` and `install_referrer` (in the app's `imtbl_audience` folder) | Deleted when Enable Mobile Attribution is on. An app killed while saving one can leave a `gaid.tmp` or `install_referrer.tmp` that `EraseAndStop` does not delete (read from the code, not tested on a device). |

## Distribution platform and Steam

If `DistributionPlatform` is not set, the SDK detects `epic` (the Epic Games Store launcher passes `-EpicPortal`, `-epicapp=` or `-epicenv=`) or `steam` (the Steam online subsystem is running), like the Unity SDK; Epic wins if both are present. At Full consent it also identifies the signed-in Steam user with `Identify`. CI compiles both on Linux with 5.5 and 5.8, and on Windows and Mac with 5.5 and 5.8 (self-hosted runners; 5.8 only on the weekly and manual runs). Neither has been run against the real Epic launcher or Steam.

`RequestTrackingAuthorization` (iOS 14+) shows Apple's prompt, reports the answer on `OnTrackingPromptResult` and sends `tracking_authorization_changed`. Your Info.plist needs `NSUserTrackingUsageDescription`. The SDK never shows the prompt itself.

## Behaviour to know

- Events are buffered, written to `Saved/imtbl_audience/queue/`, and sent every 5 seconds
  (20 per request). Offline, they stay on disk (up to 30 days) and go out later.
- Failed sends back off 5, 10, 20, 40, then 60 s, with +-25% jitter so a fleet does not retry in step. By status:
  408 and 429 keep the events and honour `Retry-After`; 401 and 403 (a wrong key, say) keep the events and back off, so
  fixing the key delivers them; 413 halves the batch until a single event, which is dropped if still too large;
  other 4xx, 501 and 505 drop the batch and report it; other 5xx and network errors keep it. No gzip.
- On exit, or on **Shutdown**, the SDK persists what is queued; it is sent on the next launch or the next **Init**. Call
  **Flush** or **Flush Async** earlier if you need it sooner.
- Failures that are not your fault (rejected batch, offline) arrive on **On Error** and in the log
  (`LogImmutableAudience`). Argument mistakes make the call return `false` and log a warning.
- Setup problems found at **Init** are logged as warnings in `LogImmutableAudience`: a base URL that is not `https`,
  Full as the default consent, and a flush size above the server's batch limit of 100. A missing key makes **Init**
  fail instead. Unreal removes engine logging from Shipping builds by default, so these show in the editor and
  Development builds.
- Everything runs on the game thread. Call the subsystem from the game thread.
- Events sent in test mode get no stored session ID on the server, and the stored session ID is assigned by the server and
  differs from `GetSessionId`. To check a test run, read `session_id` in the properties of `session_start`,
  `session_heartbeat` and `session_end`, which carry the SDK's own session ID.

## Device data

The SDK adds the same device data as the Unity SDK, under the same names. Message `context` gets `userAgent` (the text
Unity sends for the OS, such as `Mac OS X 15.7.4`, `Windows 11  (10.0.26200) 64bit` or `iOS 26.6.2`; the backend reads the
OS family from it), `timezone` (an IANA zone ID such as `Pacific/Auckland`, left out when none is found; Unity sends .NET's
`TimeZoneInfo.Local.Id`, which may be a Windows zone name on Windows), `locale` (the OS regional setting, for example `en-NZ`) and `screen` (`1920x1080`,
the primary display). `game_launch`
gets `platform` (`Windows`, `macOS`, `Linux`, `iOS`, `Android`), `is_editor`, `version`, `build_guid`, `os_family`,
`device_model`, `gpu`, `gpu_vendor`, `cpu`, `cpu_cores`, `ram_mb`, `screen_dpi` and, on iOS, `screen_scale`, plus
`engine_version` in place of Unity's `unity_version` (the backend reads neither). Unreal reports a DPI scale factor,
not DPI, so `screen_dpi` is derived from it (96 per 1.0, 163 on iOS) and is approximate. `device_model` is the maker and
model of the machine, as Unity's `SystemInfo.deviceModel` gives it: `System Product Name (ASUS)` on Windows (the BIOS product
and maker strings, placeholders included), `Mac14,2` on Mac, `iPhone17,3` on iOS and `samsung SM-S948U` on Android. It is
left out where no model can be read (Linux) rather than repeating `cpu`; on iOS `cpu` is that same device ID, the only CPU text the engine gives there. Nothing is sent at consent
`None`, and a game_launch built at `None` is not replayed later. CI builds the plugin and runs its tests on Linux with 5.5 and 5.8, and on Windows and Mac with 5.5 and 5.8 (self-hosted runners; 5.8 only on the weekly and manual runs). The iOS and Android paths have not been built.

## Dependencies

Audience is one plugin with one module. It needs no other plugin of ours.

`OnlineSubsystem` stays a hard dependency, used only to detect Steam and read the Steam user. Making it optional was
looked at and left alone: the `.uplugin` `"Optional"` flag does not stop the engine enabling the plugin, and
`Build.cs` has no reliable way to see whether it is enabled for the target (a project may rely on the engine default
without listing it), so a guard would either never take effect or, if it guessed wrong, silently turn off Steam
detection or break the build. A game that must not load it needs a source change.

## iOS privacy manifest

`Resources/PrivacyManifest/Base/PrivacyInfo.xcprivacy` (no tracking) and `.../Attribution/PrivacyInfo.xcprivacy` (IDFA,
tracking domain `api.immutable.com`) mirror the two Unity files. `ImmutableAudience.Build.cs` picks the attribution one
when `bEnableMobileAttribution=True` is in the project's `DefaultGame.ini` section
`[/Script/ImmutableAudience.ImmutableAudienceSettings]`, and the base one otherwise, and adds it with
`AdditionalBundleResources` (destination: the root of the `.app`). They declare what the code does: the SDK-generated
device and anonymous ID, the user ID (Full consent), usage and purchase events, and the device details above, all for
analytics and linked to the user; the attribution variant marks Device ID as tracking because of the IDFA. No
required-reason API is declared: the plugin calls none itself, it goes through the engine's file APIs. Unity's file
puts the IDFA under Advertising Data; Apple defines the IDFA as Device ID, which is what this one does.

**Not verified on a real iOS build.** The engine's Mac toolchain copies `AdditionalBundleResources` into the bundle; the
iOS toolchain source on disk does not obviously do the same, so the file may not reach the `.app`. To check, package for
iOS and look for `PrivacyInfo.xcprivacy` at the root of `YourGame.app` in the `.ipa` (unzip it), or run the Xcode
archive's Privacy Report. If it is missing, copy the matching file into your project at
`Build/IOS/Resources/PrivacyInfo.xcprivacy` (or merge it into the manifest your project already ships; that is the usual place
for an app-level manifest, but confirm it for your engine version) and keep it in step with the attribution setting yourself.
A project or another plugin shipping its own manifest at the same place replaces this one: merge them. The attribution
variant is only right if your game really uses the IDFA; Apple also wants `NSUserTrackingUsageDescription`.

## Google Play data safety

For the Data safety form, with the SDK's defaults. Anything you pass to `Track` or `Identify` is yours to add. Confirm
with your legal team.

| Data type | Collected | Shared | Purpose | Notes |
| --- | --- | --- | --- | --- |
| Device or other IDs: SDK-generated device and anonymous ID | Yes (consent Anonymous and above) | No | Analytics | Not hardware IDs; deleted at consent None |
| Device or other IDs: Android advertising ID | Only with Enable Mobile Attribution and consent Full | No | Analytics, attribution | Adds the `AD_ID` permission; read only at Full |
| Device or other IDs: Play install referrer | Only with Enable Mobile Attribution and consent Full | No | Analytics, attribution | Once per install |
| User IDs: the ID you pass to `Identify` | Only if you call it, consent Full | No | Analytics | |
| App activity: in-app events and sessions | Yes | No | Analytics | |
| App info and performance: OS, device model, GPU, CPU, memory, screen, language, time zone | Yes | No | Analytics | |
| Purchases: purchase events you report | Only if you call `TrackPurchase` | No | Analytics | |

Data is encrypted in transit (HTTPS). `EraseAndStop` stops tracking and deletes this device's copy, except the pending consent request (it holds the anonymous ID until the backend accepts it), the saved None and a few flags; "Delete my data" lists them all. Data already sent stays until your own server calls the erase endpoint with your secret key. Read the anonymous ID with `GetAnonymousId` before you call `EraseAndStop`: it deletes the ID, and your server needs it (or the user ID) to ask for the erase.

## Layout

```
Source/ImmutableAudience/                        The module: Build.cs, Unreal glue (subsystem, FHttp / file adapters, settings, device data).
Source/ImmutableAudience/ImmutableAudienceCore/  Engine-free C++17: consent, identity, sessions, queue, retry, and the JSON value type. Written to run without Unreal; its tests are in `Tests/core` at the repository root, not in the release zip.
Resources/PrivacyManifest/                       The two iOS privacy manifests (see "iOS privacy manifest").
```

