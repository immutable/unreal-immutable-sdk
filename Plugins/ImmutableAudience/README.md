# Immutable Audience for Unreal Engine

Analytics and attribution for [Immutable Audience](https://docs.immutable.com/audience).
Native C++ over HTTPS: no embedded browser, no Passport dependency. Written for Unreal Engine 5.5 to 5.8.

> **Status:** alpha. APIs and behaviour may change between releases.

| Platform | Status |
| --- | --- |
| Windows, Mac, Linux | Built and tested in CI. Linux runs 5.5 and 5.8. Windows and Mac (self-hosted runners) run 5.5 on pull requests and add 5.8 on the weekly and manual runs. |
| Android | Built and packaged in CI. Not tested on a device yet. |
| iOS | Not supported yet. |
| PlayStation 5, Xbox, Switch | Only the distribution platform name is set (`playstation`, `xbox`, `switch`). Never built. |

Setup is in the [Unreal SDK guide](https://docs.immutable.com/audience/track/unreal-sdk). Every call, setting, event and
status rule is in the [SDK reference](https://docs.immutable.com/audience/reference/sdks#unreal-sdk).

## Install

1. Download `ImmutableAudience-X.Y.Z.zip` from the [Releases page](https://github.com/immutable/unreal-immutable-sdk/releases)
   (the releases tagged `audience/vX.Y.Z`). Use the attached ZIP, not `Source code (zip)`: that is the whole repository
   with the v1 plugin at its root, and Unreal does not load Audience from it.
2. Unzip it into your game's `Plugins/` folder, so you get `Plugins/ImmutableAudience`.
3. Open your project. If it is Blueprint-only, add one C++ class first (Tools > New C++ Class, parent class None, any
   name). Unreal then asks you to close the editor. Close it, reopen the project and answer Yes if Unreal offers to
   rebuild. Without a class, Unreal may not be able to build the plugin.
4. Enable **Immutable Audience** in Edit > Plugins. Unreal asks you to restart the editor, then it may ask to
   rebuild: answer Yes.
5. For C++, add `"ImmutableAudience"` to `PublicDependencyModuleNames` in your game module's `Build.cs`,
   then build your project. The editor can open with no error before a `Build.cs` change is compiled, so build it
   yourself.

The plugin is source only, so it is compiled on your machine. You need the platform's C++ toolchain (Visual Studio on
Windows, Xcode on Mac), even for a Blueprint project. Do not clone this repository into `Plugins/`: Unreal does not
look for plugins below a folder that already holds a `.uplugin` file, and this repository has the v1 plugin at its root.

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

The SDK sends `session_start`, `session_heartbeat`, `session_end`, `game_launch`, `first_launch` / `app_updated` and
`scene_loaded` / `scene_unloaded` by itself. `button_clicked` is off until you switch it on.
`Track` takes string values only: use `TrackJson` for numbers and booleans. `TrackMilestoneReached(Name)` sends the
property `milestone_name` (not `name`, which the backend would read as the player's name), and so must
`Track("milestone_reached", ...)`.

| Call | What it does |
| --- | --- |
| `Shutdown` | Ends the session and saves unsent events to disk. `Init` works again afterwards. To send them now, call `FlushAsync` first and `Shutdown` from its callback. |
| `Flush` | Sends everything queued, with no result. |
| `FlushAsync` | Sends everything queued, then calls you back once, on the game thread, with `bSuccess` and an `Error` text (an **On Complete** pin in Blueprint, a delegate or a lambda in C++). `bSuccess` is `false` when events were left queued (offline, a server error, waiting out a retry), a batch was rejected, the SDK was shut down mid-send, or it is not running. Unsent events stay queued and are retried; rejected ones are dropped. The callback can run before `FlushAsync` returns, so if you send again from it after a failure, wait a few seconds first. |
| `GetQueueSize` | Unsent events, in memory and on disk. It counts the queue files on each call, so do not call it every frame. |
| `GetAnonymousId`, `GetDeviceId` | Empty at consent `None`, before `Init` and after `Shutdown`. `Reset` replaces the anonymous ID; the device ID survives it. |
| `GetUserId`, `GetCurrentIdentityType` | The user from the last `Identify`. Empty, or `false` for the type, after `Reset`, below Full consent and before `Init`. |
| `TrackAchievementUnlocked(Id, Name, Type)` | `Type` is optional: `None` sends only the ID and name. |
| `TrackProgression`, `TrackResource` | A score of 0 and a duration of 0 or less are not sent. Amounts and durations are `double`. |

## Automatic events

Each group has a switch, a cap per session and a share of sessions that send it, in Project Settings > Plugins >
Immutable Audience > Automatic Events.

| Group | Events | Default | Max per session | Consent needed |
| --- | --- | --- | --- | --- |
| Level events | `scene_loaded` (`scene_name`, `load_mode`, `previous_scene_name`), `scene_unloaded` (`scene_name`, `load_mode`) | on | 50, both events together | Anonymous |
| First launch | `first_launch` | on | 1 | Anonymous |
| App updated | `app_updated` (`previous_version`, `version`) | on | 1 | Anonymous |
| Button clicks | `button_clicked` (`element_id`, `element_type`, `scene_name`) | **off** | 50 | Anonymous |

- **Sample rate** (0 to 1, default 1) is the share of sessions that send the group, decided once per session. Leave it
  at 1 for first launch and app updated: a player sampled out never sends them later. A cap of 0 sends nothing.
- `first_launch` and `app_updated` are decided at `Init` and held until consent allows them. Level events and button
  clicks are dropped below Anonymous, and a map seen without consent is never reported later.
- **Level events.** A map load sends `scene_loaded` with `load_mode` `single`. A streamed-in sublevel sends it with
  `additive`, and its removal sends `scene_unloaded`, but only for a sublevel whose load was reported. World Partition
  cells, Level Instances and sublevels that load as part of a map load are not reported. Maps loaded before the SDK
  started, and the map you press Play on in Play In Editor, are not reported either. Map names are sent as they are:
  do not put player data in them.
- **Button clicks.** The SDK listens to each UMG button's own `OnClicked`, so a mouse click, a tap, Enter or Space and the
  gamepad accept button each count once, in Shipping builds too. It sends the widget name as `element_id`, never the
  label. Buttons are found by a scan ten times a second, so a tap in the first tenth of a second after a widget is built is
  missed. Plain Slate buttons and other widgets such as checkboxes are not counted. Name your buttons: a name such as
  `BuyDragonSwordButton` can reveal unreleased content.
- **Duplicate warning.** If your game calls `Track` with one of these names while its group is on, or with a name the SDK
  always sends (`game_launch` and the session events), the SDK logs one warning per name in `LogImmutableAudience` and
  still sends your event, so both arrive.

## Where it runs

The subsystem is not created for dedicated servers or commandlets, and not in the editor or Play In Editor if
**Enable In Editor** (default on) is turned off. Where it is not created, `GetSubsystem<UImmutableAudienceSubsystem>()`
returns null: null-check it in C++ code that also runs on a dedicated server or with Enable In Editor off. Every PIE client
gets its own queue, identity and consent files under `Saved/ImmutableAudiencePIE/<instance>/`, and editor events are always
marked as test traffic.

Losing focus pauses the session and regaining it resumes. A pause longer than 30 seconds ends the session on resume and
starts a new one (fixed, not a setting).

## Consent

| Level | What is sent |
| --- | --- |
| `None` | Nothing. The anonymous and device IDs are deleted. |
| `Anonymous` | Events with an anonymous ID and a device ID. |
| `Full` | Also the user ID after `Identify`, and, on Android with Enable Mobile Attribution on, the advertising ID and install referrer. |

Events captured before a downgrade keep the level they were captured at and are still sent. If the ID file cannot be
deleted when consent goes to `None`, `OnError` reports `EraseFailed` (see below). Every consent change is also
sent to the backend as a `PUT` to `/v1/audience/tracking-consent`. Until the backend acknowledges it, the request is kept
under `Saved/imtbl_audience/consent_sync/` and resumed at the next `Init`, so an opt-out made offline, or just before the
app was killed, is still delivered. The file holds only `status`, `source` and the anonymous ID the change applies to, and
is deleted on success or after 30 days. An older change is never sent after a newer one. If the delete fails after the
backend has answered, the record is listed in `erase_pending` and never sent again, so a stuck file never holds back a
newer change. A warning is logged once per run (no error), and the SDK deletes it again at the next `Init` and before
consent is raised.

### Mobile attribution (Android)

Off by default. Turn on `Enable Mobile Attribution` in Project Settings > Immutable Audience > Mobile to send:

| Data | None | Anonymous | Full |
| --- | --- | --- | --- |
| `gaid`, `gaid_limit_ad_tracking` on `game_launch` | no | no | yes, from the first launch when Google Play services answers within 5 seconds |
| `install_referrer_received`, once per install | no | no | yes, usually from the second launch |

Below Full the SDK never asks Google for an advertising ID. At `Init` it reads the ID again, in the background, and
holds `game_launch` until the read finishes or 5 seconds pass. The SDK keeps no copy of the ID between launches and
never takes it from an earlier one, so a player who resets or deletes it, or turns off ad personalisation, is never sent
the old one. Once `game_launch` is queued, it sits in the event queue on disk until it is sent, like every event, and a
later drop below Full does not recall it; `EraseAndStop` deletes it. If the
read fails or runs out of time, `game_launch` goes out without either key, with its original timestamp. If the player
limits ad tracking, or Android returns the all-zeros ID, only `gaid_limit_ad_tracking` (true) is sent. A held
`game_launch` is sent at once on pause, background, `Flush` and `Shutdown`, and dropped by `EraseAndStop`, `Reset` or
consent `None`. The install referrer is fetched in the background and saved for the next launch, so it usually arrives
from the second launch. Turning the setting on adds the `AD_ID` permission and
the Google Play install referrer and advertising ID libraries to the Android build. Turning it off leaves them out, but the
build still carries a small Java class that forgets the advertising ID and deletes the saved referrer when consent drops
below Full or on `EraseAndStop`, so a file from an earlier build is removed too. Nothing is sent on iOS or on desktop, whatever the setting.

### Delete my data

`EraseAndStop` sets consent to None (the backend is told), deletes the identifiers and drops every unsent event. Call
`Flush` first to keep queued events. On Android it also forgets the advertising ID, deletes the saved install referrer
(and any advertising ID file an earlier build saved), and removes the flag that says the referrer was sent (so a later
opt-in can send it again). The saved None stays, so the player remains opted out at the next launch. It does nothing
before `Init` or after `Shutdown`. What it leaves under `Saved/imtbl_audience/`:

- `consent_sync/`, on purpose: the backend still has to be told. It holds the anonymous ID until the backend accepts the
  call, and is dropped after 30 days or when the backend rejects it for good.
- `app_version` (the game's version): it holds no player data.
- Anything the OS refuses to delete (a locked file, say). See below.

If the disk refuses to save None, `OnError` reports `ConsentPersistFailed` and the SDK writes None straight into the
existing consent file. If that fails too, the file is deleted and the next launch uses **Default Consent**.

#### When a file cannot be deleted

`OnError` gets `EraseFailed` once per attempt, naming what is left: the identity file, queued event files, the saved
advertising ID or install referrer files (Android: `install_referrer`, the `.tmp` file of each, and the `gaid` files an
earlier build saved), or a folder that could not be read. Before it deletes anything,
`EraseAndStop` writes `Saved/imtbl_audience/erase_pending`. After it finishes, that file lists only what survived, and it
is removed when nothing did. While a file is listed:

- A queued event file is never sent, and does not count in `GetQueueSize`.
- The identity file is never read. New IDs are made and written over it, or kept in memory if that write fails too.
- A listed advertising ID or install referrer file is never read, so its value is never sent.
- The SDK deletes the listed files again at every `Init` (before anything is sent) and before consent is raised above
  `None`, and reports `EraseFailed` again if they are still there.
- An `Init` that finds a saved `None` also deletes the identity file, and a failure is recorded and reported the same way.

If `erase_pending` itself cannot be saved, the list is kept in memory, so nothing listed is sent or reused for the rest of
the run, but a later launch cannot try again. The message then says so. An empty, corrupt or unreadable `erase_pending`
is treated as "everything may be left over": the next `Init` deletes every queued event and the identity file. It never
hides or deletes consent records, which may hold an opt-out the backend has not received yet.

Plain `SetConsent(None)` keeps queued events (they are still sent), so only a failed delete of the ID file is recorded
and reported. `SetConsent(Anonymous)` and `SetConsent(None)` also forget the advertising ID and delete the saved install referrer
(Android), and a failed delete of those is recorded and reported the same way. An event file that was sent, or dropped by
`Reset`, and then could not be deleted is also listed so it is never sent twice. That case only logs a warning, because
nothing was erased on request.

`EraseAndStop` deletes this device's copy only. Data already sent stays until your own server calls the erase endpoint
with your secret key, which needs the anonymous or user ID: read it with `GetAnonymousId` before you call `EraseAndStop`.

## Behaviour to know

- Events wait in memory and are saved to `Saved/imtbl_audience/queue/` every **Flush Interval Seconds** (5), or once
  **Events Before Disk Save** (20) are waiting. They are sent every Flush Interval Seconds, up to 20 per request. The
  queue holds at most 10,000 events (the oldest go first), and offline events stay on disk for up to 30 days.
- Failed sends are retried with a growing delay (up to 60 s). 401 and 403 keep the events, so fixing a wrong key delivers
  them; other 4xx drop the batch and report it.
- Failures that are not your fault (a rejected batch, offline) arrive on **On Error** and in `LogImmutableAudience`.
  Argument mistakes make the call return `false` and log a warning. Setup problems found at **Init** (a base URL that is
  not `https`, Full as the default consent) are logged as warnings; a missing key makes **Init** fail. Unreal removes
  engine logging from Shipping builds by default.
- Everything runs on the game thread. Call the subsystem from the game thread.
- If `DistributionPlatform` is not set, the SDK detects `epic` (the Epic Games Store launcher passes `-EpicPortal`,
  `-epicapp=` or `-epicenv=`) or `steam` (the Steam online subsystem is running); Epic wins if both are present. At Full
  consent it also identifies the signed-in Steam user.

## Privacy notes

- **Device data.** Message `context` carries `userAgent` (the operating system text, which the backend reads the OS family
  from), `timezone`, `locale` and `screen`. `game_launch` carries the platform, build and engine version, device model, GPU,
  CPU, memory and display details. `screen_dpi` is derived from Unreal's DPI scale factor, so it is approximate. Nothing is
  sent at consent `None`.
- **Google Play data safety.** With the defaults the SDK collects a device and anonymous ID, in-app events and sessions,
  and device details, all for analytics and not shared. The advertising ID and install referrer need Enable Mobile
  Attribution and Full consent. User IDs come only from your `Identify` calls and purchases from your `TrackPurchase`
  calls. Confirm the form with your legal team.

## Known limits

- Android is built and packaged in CI but has not been tested on a device: the advertising ID read, the install referrer and
  the delete of the saved values have never run on a phone. The consent rules and the erase rules are tested in the
  engine-free core. iOS and console code has never been built or run.
- The Blueprint-only install in Install step 3 was tried by hand only on Windows, with Unreal 5.5.4 from the Epic
  Launcher. It has not been tried on Mac or on other engine versions.
- Steam and Epic detection have not been run against the real Steam client or Epic launcher. The Steam user is identified
  once, at `Init`, and only if consent is already Full then.
- Button clicks are tested by pressing a button's widget directly, not in a game with a window, on a phone, on a Windows
  touchscreen or on a CommonUI button. Enable In Editor and Play In Editor have not been run in CI.
- The backend accepting any properties for `scene_loaded`, `scene_unloaded` and `button_clicked` was read from its
  validation code, not checked with a live send.
- `OnlineSubsystem` is a hard dependency, used only to detect Steam and read the Steam user. A game that must not load it
  needs a source change, because `Build.cs` cannot reliably tell whether it is enabled.
