# CI for the Unreal SDK

## Layers

| Layer | What it proves | Where it runs | Status |
| --- | --- | --- | --- |
| 1. Core tests | Audience logic, wire format, retry, consent, sessions | GitHub-hosted Linux, macOS, Windows; plus an ASan/UBSan job | **In place** (`.github/workflows/audience-core.yml`). Passport has the same layer in `.github/workflows/passport-core.yml`; neither workflow has run on GitHub yet |
| 2. Engine compile + Automation | Both modules build against real Unreal versions; settings and subsystem load | Linux container with the engine, headless | **Not built yet** |
| 3. Windows / Android / iOS builds | Platform-specific code compiles and packages | Windows, Android, macOS runners | **Not built yet** |
| 4. Sample game + sandbox | A packaged game really sends events to the backend | Layer-2 image plus a test key | **Not built yet** |
| 5. Real devices | iOS and Android behave | Device farm, nightly | **Not built yet** |

Layer 1 needs no secrets, so pull requests from forks run it too.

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

1. Build and push the Linux image for the version (step 1 above). For macOS, zip the launcher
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
- Which engine versions do customers use? The first Audience customer is on 5.8.1.
- Device farm budget for layer 5.

## Packaging

`.github/scripts/package-plugin.sh <PluginName> [outdir]` builds a source-only, reproducible zip per plugin (no `Binaries`, `Intermediate` or `Saved`). Run twice on the same tree it gives byte-identical output. It is not yet wired into a release workflow, and Fab's submission rules have not been checked against the result.
