# Supported versions

| Thing | Supported | Why |
| --- | --- | --- |
| Unreal Engine | **5.0 to 5.8** | Decided by the SDK owner. The first Audience customer is on 5.8.1. **5.5 to 5.8 is the evidenced range. 5.0 to 5.4 was added as a target on request: nothing has been compiled on any version, and the first CI run on 5.0 decides whether it holds.** |
| Android Gradle Plugin / Gradle | 5.5 and later: 8.5.2 / 8.7 (what the engine ships). 5.3: AGP 7.4.2 from a forum build log. Others not found. | Epic's release notes for 5.5 and 5.8 say not to change them. Every Android library the UPL files add must work with the engine's pair. |
| Android compile SDK | 5.5 and later: 34. 5.1 to 5.4: 30 (Epic's page, as summarised). 5.0: not found. | The engine's minimum for compiling. The Java compile job in CI uses the API 34 `android.jar` for 5.5 and later and API 30 for the older range. |
| Android minimum SDK | 26 | The engine's minimum install SDK. |
| JDK | 5.5 and later: 21. Before that: 11 or 17 (forum reports). | What the engine's Android tooling uses. The Java compile job in CI uses it, with `--release` set to the lowest language level. |
| C++ | cores: C++17; glue: whatever the engine uses (C++20) | The cores must stay engine-free. |

## Desktop and iOS toolchains the engine uses

From each version's release notes (Platform SDK Upgrades). 5.0 to 5.5 is quoted from the page HTML; 5.6 to 5.8 is a
model summary, and for 5.8 the page served under the 5.9 URL was used, so treat those rows as unconfirmed.

| Engine | iOS target SDK | Xcode / macOS minimum | Windows | Linux clang | Engine C++ |
| --- | --- | --- | --- | --- | --- |
| 5.0 | 14+ | 12.4 / 10.15.7 | VS 2019 16.11.5 | 11 | not found |
| 5.1 | 15+ | 13.4.1 / 12 | VS 2019 16.11.5 or VS 2022 | 13 | not found |
| 5.2 | 15+ | 14.1 / 12.5 | VS 2022 17.4+ | 15 | not found |
| 5.3 | 15+ | 14.1 / 12.5 | VS 2022 17.4+ | 16 | C++20 |
| 5.4 | 15+ | 14.1 / 13 | VS 2022 17.4+ | 16 | not found |
| 5.5 | 15 | 15.2 / 13.5 | VS 2022 17.10+ | 18 | not found |
| 5.6 | 15+ | 16 / 14 | VS 2022 17.14+ | 18 | not found |
| 5.7 | 15+ | 15.2 (iOS block 16.1) / 14 | VS 2022 17.14+ | 20 | not found |
| 5.8 | 17+ | 26.0 for iOS (summary) | VS 2022 17.14+, VS 2026 recommended | 20 | not found |

What this means for the code:
- Our modules pin `CppStandard = Cpp17`, which works on every version (5.3 and later compile engine modules as C++20 and
  allow other modules to stay on C++17). The cores use only C++17 library features, mainly `std::variant` and
  `std::optional`. They do not use `<filesystem>` or `<charconv>`, which older macOS and libc++ lack.
- The oldest toolchains are VS 2019 on 5.0 and 5.1 and clang 11 on Linux 5.0. The core CI runs on current compilers, so
  those two are not covered by any CI job.
- ATT needs iOS 14 and `ASWebAuthenticationSession` needs iOS 12, both below the lowest target SDK above.

## Android libraries (UPL gradle lines)

| Library | Version | Compile SDK it needs | Why not newer |
| --- | --- | --- | --- |
| `androidx.browser:browser` | 1.8.0 (5.5 and later), 1.3.0 (5.0 to 5.4) | 34 / none | 1.9.0 and later need compile SDK 36 and AGP 8.9.1, which the engine does not ship. 1.4.0 and later declare a compile SDK of 31 or more, and the older engines' value is unconfirmed, so 5.0 to 5.4 use 1.3.0, the newest release without one. `ImmutablePassport.Build.cs` picks the matching UPL file (`ImmutablePassport_UPL_Android_Legacy.xml`); CI checks that the two files differ only in this line. |
| `com.google.android.gms:play-services-ads-identifier` | 18.3.0 | 1 | Latest |
| `com.android.installreferrer:installreferrer` | 2.2 | n/a | Latest |

The numbers were taken from Epic's 5.5 and 5.8 release notes (5.5 through a summary, 5.8 verbatim) and from each
library's `aar-metadata.properties`. The notes for 5.6 and 5.7 could not be read, and the engine's Android tooling for
them is assumed to match, not confirmed. Epic's documentation is blocked in the in-app browser and the fetch tool returns summaries, so none of the older-engine figures is verbatim.

## When the range changes

CI builds only the oldest and newest supported engine (an API that works on both almost always works in between, and each extra version is a slow, large job). Update this file, the `UE_VERSIONS` default in `.github/workflows/unreal-build.yml`, `EngineAssociation` in
`Samples/ImmutableSample/ImmutableSample.uproject` (the oldest version), and the README line.
