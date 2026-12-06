# CI for the Unreal SDK

## Layers

| Layer | What it proves | Where it runs | Status |
| --- | --- | --- | --- |
| 1. Core tests | Audience logic, wire format, retry, consent, sessions | GitHub-hosted Linux, macOS, Windows; plus an ASan/UBSan job | **In place** (`.github/workflows/audience-core.yml`, `passport-core.yml`), now with a 60 second libFuzzer run on the Passport parsers (it has not run on GitHub; the targets link and run locally with a stub driver, not with libFuzzer) |
| 2. Engine compile + Automation | Both modules build against real Unreal versions; settings and subsystem load | Linux container with the engine, headless | **Workflow written, never run, switched off** (`unreal-build.yml`, Linux container; runs the `Immutable.*` Automation tests against `Samples/ImmutableSample`) |
| 3. Windows / Android / iOS builds | Platform-specific code compiles and packages | Windows, Android, macOS runners | **Workflow written, never run, switched off** (`unreal-build.yml`, self-hosted runners; packages both plugins with `BuildPlugin`, Windows and Mac also run the Automation tests). Android Java also compiles on every pull request in `android-java.yml` |
| 4. Sample game + sandbox | A packaged game really sends events to the backend | Layer-2 image plus a test key | **Not built yet** |
| 5. Real devices | iOS and Android behave | Device farm, nightly | **Not built yet** |

Layer 1 needs no secrets, so pull requests from forks run it too.

## Turning on layers 2 and 3

`unreal-build.yml` is gated on repository variables so it cannot fail a pull request before the infrastructure exists.
Set these under Settings, Secrets and variables, Actions.

| Name | Kind | Meaning |
| --- | --- | --- |
| `UE_CI_ENABLED` | variable | `true` switches the jobs on |
| `UE_VERSIONS` | variable | JSON list of engine versions for the Linux container, default `["5.5","5.8"]` (the oldest and newest supported version: an API that works on both almost always works in between; see [supported-versions.md](supported-versions.md)) |
| `UE_LINUX_RUNNER` | variable | Runner label. Set to `ubuntu-24-04-8-cores` (the organisation's 8 core runner, also used by platform-services). A stock `ubuntu-latest` has 2 cores and builds the two plugins plus the sample in about 8 minutes. |
| `UE_IMAGE_FLAVOR` | variable | Epic image tag prefix, default `dev` (so `dev-5.5`). Try `dev-slim` for a smaller pull; the tag is unconfirmed. |
| `EPIC_GHCR_USER`, `EPIC_GHCR_TOKEN` | secrets | A GitHub account linked to an Epic account (to pull `ghcr.io/epicgames/unreal-engine`) and a token with `read:packages`. Replace with the org-private image from the runbook below when it exists. |
| `UE_MAC_ROOT`, `UE_IOS_ROOT`, `UE_WIN_ROOT`, `UE_ANDROID_ROOT` | variables | Engine install path on a self-hosted runner labelled `self-hosted`, the OS, and `unreal`. Leave one unset to skip that platform. Each runner has one engine: install the oldest supported, 5.5. |

`.github/scripts/unreal-ci.sh <UE_ROOT> <platform>` does the work and can be run by hand. It packages each plugin, then
(Linux, Mac, Windows) builds the sample project's editor target and runs `Automation RunTests Immutable`. It reads the
Automation report instead of trusting the editor's exit code, and fails if fewer than 7 tests ran, which means the
plugins did not load. Pull requests from forks are skipped, because they cannot read the secrets.

**It was written from the UAT and container documentation and has never been run. Expect to fix paths, flags and
permissions on the first real run; try Linux first.** The container job starts as root and drops to the image's `ue4`
user for the engine, which differs from runbook step 3 (run as the runner's user ID): change one to match once the
first run shows which works. Android and iOS only package. The sandbox harness needs a person to sign in, so it cannot
run in CI.

## Run layer 1 locally

```bash
Tests/core/run_local.sh          # system C++ compiler only
```

or with CMake, as CI does (see `Tests/README.md`).

## Building layer 2 (runbook)

The design follows Sentry's Unreal SDK (`getsentry/sentry-unreal`, read December 2026).

1. **Engine image.** Build or pull a Linux engine image per supported version and push it to
   an org-private registry. Sentry builds its own with `ue4-docker` from an engine fork
   (needs a GitHub account linked to Epic) and keeps them in `ghcr.io/<org>/unreal-docker`.
   Epic also publishes `ghcr.io/epicgames/unreal-engine` (`dev`, `dev-slim`). Confirm with
   legal that mirroring into our registry is allowed before relying on it.
2. **Runner.** Images are tens of GB. Sentry uses GitHub larger runners with a *custom image*
   that a weekly workflow pre-pulls every engine image into. Check that our GitHub plan
   includes larger runners and custom images.
3. **Container user.** Run the container as the runner's user ID, not root. UE 5.4+ needs IPv6
   enabled in the container.
4. **Command.**
   `UnrealEditor-Cmd <Project>.uproject -ExecCmds="Automation RunTests ImmutableAudience; Quit"`
   `-unattended -nopause -nullrhi -nosplash -nosound -stdout -ReportExportPath=<dir>`
   Check the exact flag combination on each engine version: `-NullRHI` combined with other flags
   has caused trouble on Windows.
5. **Matrix.** Pull requests: the oldest supported version plus the latest three. `main`: all
   supported versions. macOS and iOS: latest only until a macOS engine package exists.
6. **Fork pull requests** run layers 1 only. Never give self-hosted runners to fork code.

## Adding a new engine version

1. Build and push the Linux image for the version (step 1 above). For macOS, ZIP the launcher
   install and push it as an OCI artifact (Sentry's `ue-oci-macos` workflow does this).
2. Add the version to the layer-2 matrix and to the weekly custom-image workflow.
3. Take the compiler and platform-SDK versions from Epic's release notes
   ("IDE version the build farm compiles against"). If headers fail with the minimum, use the
   recommended one and tell Epic.
4. Run the matrix on a branch. Fix compile errors in `Private/` first; add an engine-version
   gate only in one compat header.

## Open questions

- Does our GitHub plan include larger runners and custom images?
- May we mirror Epic's container images (EULA)?
- Supported range is 5.5 to 5.8 (decided). Which versions do other customers use?
- Device farm budget for layer 5.

## Packaging

`.github/scripts/package-plugin.sh <PluginName> [outdir]` builds a source-only, reproducible ZIP per plugin (no `Binaries`, `Intermediate` or `Saved`). Run twice on the same tree it gives byte-identical output. It is not yet wired into a release workflow, and Fab's submission rules have not been checked against the result.

## Platform builds, readiness check, build cache

- **Sample builds.** Every platform builds `Samples/ImmutableSample`, which loads all four plugins. Linux, Mac and Windows
  build the editor, run the Automation tests and compile the Shipping game target. Android runs `BuildCookRun` through
  to an APK (this is what exercises the UPL merge, Gradle and the Java). iOS compiles and links the game target (no
  cook or ipa: signing needs a provisioning profile). `BuildPlugin` is no longer used: it cannot resolve plugin
  dependencies. **The Android and iOS steps have never run; expect to fix flags on the first run.**
- **Readiness check.** `.github/scripts/check-plugins.py` (workflow `plugin-checks.yml`, hosted, no engine) checks the
  `.uplugin` files and plugin trees against our reading of Fab's requirements: required fields, a 128x128 icon, each
  module's `Build.cs`, plugin dependencies listed for every module another plugin provides, no tracked binaries or build
  output, no absolute user paths, `#pragma once`, licences beside third-party code. It is not Fab's validator. Open
  warnings: no `DocsURL`/`SupportURL`, plugin versions differ from each other and from `VERSION`.
- **Build cache.** Linux caches the sample's and plugins' `Intermediate` and `Binaries` with `actions/cache`, keyed on the
  engine version and a hash of the sources, falling back to the newest cache for that engine. UnrealBuildTool rebuilds
  by file time, and a fresh checkout makes every file new, so `restore-mtimes.sh` sets old times and then touches only
  the files that changed since the cached commit. Self-hosted runners keep their workspace, so checkout uses
  `clean: false`. **Measured (one source file changed): the editor and Shipping builds went from about 70 s and 64 s to 5 s and 10 s on 5.5, and from 48 s and 44 s to 9 s and 15 s on 5.8.** The whole job barely moves (about 5 to 10 minutes), because the time is the engine image pull and the engine start-up, not compiling. A `workflow_dispatch` run cannot see the pull request's cache (different scope). What the cache
  cannot fix is the engine image pull (minutes, every run); the runbook's custom runner image with the engines
  pre-pulled does.
