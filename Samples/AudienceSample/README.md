# Audience sample game

A small Unreal project with a button for every public Immutable Audience action and a log pane that shows what the SDK did. It is the Unreal counterpart of the Unity sample in `examples/audience`, and the screen that automated tests will drive.

It is C++ only: no `.uasset` or `.umap` files. A C++ game instance builds the screen from UMG widgets when the game starts, so it can be built and read without the editor.

`Samples/ImmutableSample` is a different project. It stays the empty host that CI uses for the plugin build, the in-engine tests and the install-layout checks.

> **Status:** CI compiles this project (the editor and the Shipping game targets) on Linux, Mac and Windows with UE 5.5 and 5.8 (Mac and Windows 5.8 only on the weekly and manual runs). On Mac and Windows with UE 5.5 it also runs the game once without a window (see "Run it without a window").

## Open it

The project finds the plugin in its own `Plugins/` folder. Put the repository's `Plugins/` folder there once, from this folder. Use `Plugins/`, not the repository root: the root holds the v1 `Immutable.uplugin`.

Mac and Linux: a link, as `.github/scripts/unreal-ci.sh` does.

```bash
ln -s ../../Plugins Plugins
```

Windows: a copy, as `.github/scripts/unreal-ci.ps1` does. A junction (`mklink /J`) has not been tried.

```bat
:: Command Prompt
xcopy ..\..\Plugins Plugins /E /I
```

```powershell
# PowerShell
Copy-Item -Recurse ..\..\Plugins Plugins
```

Run the copy once. With `Copy-Item`, a second run nests `Plugins\Plugins`, so to refresh a copy delete `Plugins` first, whichever command you used. Git ignores the link and the copy.

Then open `AudienceSample.uproject`, or build the `AudienceSampleEditor` target with your usual tools. The sample is not built for iOS or Android.

## Run it

Run it as a `-game` launch. The Audience subsystem is not created in the editor or in Play In Editor unless **Enable In Editor** is on, and never in commandlets, so the buttons would fail there. A `-game` launch is neither, so it works.

```bash
UnrealEditor AudienceSample.uproject -game -windowed -ResX=1400 -ResY=900 -AudienceKey=pk_imapik-test-yourkey
```

Use `UnrealEditor.exe` on Windows and the `UnrealEditor` inside the `.app` bundle on Mac. The Development Editor target must be built first.

## Run it without a window

`-AudienceE2E` skips the panel and runs a fixed sequence: Init, consent, every Track call, Identify, Alias, Flush, Shutdown. It runs once through the C++ calls and once through Blueprint reflection (the same path a Blueprint node takes). It prints one line per step, then a summary, and ends with exit code 0 only if every step passed.

```text
AUDIENCE_E2E step=cpp.track_purchase result=pass detail=
AUDIENCE_E2E step=cpp.flush result=pass detail=every queued event was sent
AUDIENCE_E2E summary result=pass steps=33 failed=0
```

It needs a test key (`pk_imapik-test-...`) in `AUDIENCE_TEST_PUBLISHABLE_KEY` and refuses to start with anything else or with test mode off. It also needs `-AudienceBaseUrl=https://api.dev.immutable.com` and will not start with any other address, because the SDK's default is production and a test key belongs to dev. The CI scripts refuse any other base URL too. It sends real test events, so the flush needs network access. CI runs it as `.github/scripts/unreal-ci.sh <UE_ROOT> e2e` and `unreal-ci.ps1 -Mode e2e`, which add `-nullrhi -unattended -nosplash -NoSound -stdout -FullStdOutLogOutput` to the launch.

```bash
AUDIENCE_TEST_PUBLISHABLE_KEY=pk_imapik-test-yourkey UnrealEditor-Cmd AudienceSample.uproject -game -AudienceE2E \
  -AudienceBaseUrl=https://api.dev.immutable.com -nullrhi -unattended -nosplash -NoSound -stdout -FullStdOutLogOutput
```

## Set the key, URL and test mode without editing code

Later sources win.

| Source | Key | Base URL | Test mode | Consent | Press Init at start |
| --- | --- | --- | --- | --- | --- |
| `[AudienceSample]` in `Config/DefaultGame.ini` or `Saved/Config/<Platform>/Game.ini` | `PublishableKey` | `BaseUrl` | `bTestMode` | `Consent` | `bAutoInit` |
| Environment | `AUDIENCE_TEST_PUBLISHABLE_KEY` | | | | |
| Command-line | `-AudienceKey=` | `-AudienceBaseUrl=` | `-AudienceTestMode=true` | `-AudienceConsent=none\|anonymous\|full` | `-AudienceAutoInit` |

Test mode starts on (only an explicit `false` turns it off) and consent starts at anonymous. The Setup tab shows the values and changes them. An empty base URL means production. Never commit a real key: put it in `Saved/` (ignored by git), the environment or the command-line.

The key is optional at launch: type it on the Setup tab. `-AudienceKey` only fills the field in. To change the key after Init, press Shutdown, edit the key, then press Init, because Init is ignored while the SDK is running. The base URL is read when Init runs, so it needs the same Shutdown then Init.

For each Init the sample overwrites the plugin's settings in memory and puts them back when the game ends, so a play-in-editor run should not leave your key in the editor's settings.

## Use it

- **Setup**: key, initial consent, base URL, test mode, the automatic-event switches, then Init, Flush, Reset and Shutdown. Flush logs how the send ended and the queue size before and after.
- **Consent**: None, Anonymous, Full.
- **Events**: the seven preset events (`sign_up`, `sign_in`, `email_acquired`, `wishlist_add`, `wishlist_remove`, `game_page_viewed`, `link_clicked`), the typed events (purchase, progression, resource, achievement unlocked with its type, milestone reached) and a custom event with JSON properties, sent with `TrackJson`. Each event is a section that starts collapsed: click its title to open it. Fields start filled in, so one click sends a valid event.
- **Identity**: Identify with traits, update traits, Alias. Identify and Alias need Full consent.
- **Unreal**: Init from Project Settings, Flush without a result, the custom event sent with `Track` and a string map (for Blueprints, where every value is text), EraseAndStop and the offline test below.
- **Top bar**: the status (initialised, endpoint, consent, anonymous ID, user ID, session ID, queue) and the **Blueprint path** box. Tick it and every button finds the SDK function by name and calls it the way a Blueprint node does (reflection). Untick it for direct C++ calls. The log says which path each call took.
- **Log pane**: each call with what it passed and how it ended, plus the SDK's own log lines and its error callback. With Debug on, the engine's HTTP lines go to the engine log file, not the pane. A Shipping build compiles engine logging out, so the SDK lines are empty there; the call rows still show. Copy puts it on the clipboard.

### Test offline queueing, retry and the consent resend

1. Init with a key, at Anonymous or Full.
2. Unreal tab, **Point at a bad URL**. This shuts the SDK down and starts it against an address that never resolves.
3. Send events and change consent. Press Flush (Setup tab) and read the errors. The queue count in the top bar grows.
4. **Point back at the real URL**. The queued events and the consent change are sent at this Init.

The SDK reads its address when it starts, which is why each button does Shutdown then Init.

## Button names

Every control has a fixed name, listed as constants in one header, `Source/AudienceSample/AudienceSampleNames.h`. Most follow the Unity sample, for example `btn-init`, `btn-consent-full` and `btn-typed-purchase`. A test finds one in the panel's widget tree and fires it in-process:

```cpp
UAudienceSamplePanel* Panel = Cast<UAudienceSampleGameInstance>(World->GetGameInstance())->GetPanel();
Panel->FindNamed<UButton>(AudienceSampleNames::BtnInit)->OnClicked.Broadcast();
```

## Not covered

- The iOS ATT prompt, which needs the mobile build.
- Unity's Load Scene button, which needs a second map asset.
- Passport, Auth and Wallet.
