# Supported versions

| Thing | Supported | Why |
| --- | --- | --- |
| Unreal Engine | **5.5 to 5.8** | Decided by the SDK owner. The first Audience customer is on 5.8.1. **Nothing has been compiled on any version.** 5.0 to 5.4 were considered and left out: their Android tooling is older (Epic's page, as summarised, gives compile SDK 30 for 5.1 to 5.4), which would need a second set of Android libraries, and the oldest toolchains (VS 2019, clang 11) are not covered by any CI job. |
| Android Gradle Plugin / Gradle | 8.5.2 / 8.7 (what the engine ships) | Epic's release notes for 5.5 and 5.8 say not to change them. Every Android library the UPL files add must work with this pair. |
| Android compile SDK | 34 | The engine's minimum for compiling. The Java compile job in CI uses the API 34 `android.jar`. |
| Android minimum SDK | 26 | The engine's minimum install SDK. |
| JDK | 21 | What the engine's Android tooling uses. The Java compile job in CI uses it. |
| C++ | cores: C++17; glue: whatever the engine uses (C++20) | The cores must stay engine-free. |

## Desktop and iOS toolchains the engine uses

From each version's release notes (Platform SDK Upgrades). 5.5 is quoted from the page HTML; 5.6 to 5.8 is a
model summary, and for 5.8 the page served under the 5.9 URL was used, so treat those rows as unconfirmed.

| Engine | iOS target SDK | Xcode / macOS minimum | Windows | Linux clang | Engine C++ |
| --- | --- | --- | --- | --- | --- |
| 5.5 | 15 | 15.2 / 13.5 | VS 2022 17.10+ | 18 | not found |
| 5.6 | 15+ | 16 / 14 | VS 2022 17.14+ | 18 | not found |
| 5.7 | 15+ | 15.2 (iOS block 16.1) / 14 | VS 2022 17.14+ | 20 | not found |
| 5.8 | 17+ | 26.0 for iOS (summary) | VS 2022 17.14+, VS 2026 recommended | 20 | not found |

What this means for the code:
- Our modules do not set `CppStandard`: 5.8 rejects `Cpp17`, and every supported engine defaults to C++20. The cores stay
  valid C++17 (CI builds them as C++17 and as C++20 under sanitizers) and use only C++17 library features, mainly `std::variant` and
  `std::optional`. They do not use `<filesystem>` or `<charconv>`, which older macOS and libc++ lack.
- ATT needs iOS 14 and `ASWebAuthenticationSession` needs iOS 12, both below the lowest target SDK above (15).

## Android libraries (UPL gradle lines)

| Library | Version | Compile SDK it needs | Why not newer |
| --- | --- | --- | --- |
| `androidx.browser:browser` | 1.8.0 | 34 | 1.9.0 and later need compile SDK 36 and AGP 8.9.1, which the engine does not ship. Raise it only when the oldest supported engine does. |
| `com.google.android.gms:play-services-ads-identifier` | 18.3.0 | 1 | Latest |
| `com.android.installreferrer:installreferrer` | 2.2 | n/a | Latest |

The numbers were taken from Epic's 5.5 and 5.8 release notes (5.5 through a summary, 5.8 verbatim) and from each
library's `aar-metadata.properties`. The notes for 5.6 and 5.7 could not be read, and the engine's Android tooling for
them is assumed to match, not confirmed. Epic's documentation is blocked in the in-app browser and the fetch tool returns summaries, so none of the older-engine figures is verbatim.

## When the range changes

CI builds only the oldest and newest supported engine (an API that works on both almost always works in between, and each extra version is a slow, large job). Update this file, the `UE_VERSIONS` default in `.github/workflows/unreal-build.yml`, `EngineAssociation` in
`Samples/ImmutableSample/ImmutableSample.uproject` (the oldest version), and the readme line.
