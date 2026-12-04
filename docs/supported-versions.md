# Supported versions

| Thing | Supported | Why |
| --- | --- | --- |
| Unreal Engine | **5.5 to 5.8** | Decided by the SDK owner. The first Audience customer is on 5.8.1. Versions outside the range may work and are not tested. |
| Android Gradle Plugin / Gradle | 8.5.2 / 8.7 (what the engine ships) | Epic's release notes for 5.5 and 5.8 say not to change them. Every Android library the UPL files add must work with this pair. |
| Android compile SDK | 34 | The engine's minimum for compiling. The Java compile job in CI uses the API 34 `android.jar`. |
| Android minimum SDK | 26 | The engine's minimum install SDK. |
| JDK | 21 | What the engine's Android tooling uses. The Java compile job in CI uses it. |
| C++ | cores: C++17; glue: whatever the engine uses (C++20) | The cores must stay engine-free. |

## Android libraries (UPL gradle lines)

| Library | Version | Compile SDK it needs | Why not newer |
| --- | --- | --- | --- |
| `androidx.browser:browser` | 1.8.0 | 34 | 1.9.0 and later need compile SDK 36 and AGP 8.9.1, which the engine does not ship. Raise it only when the oldest supported engine does. |
| `com.google.android.gms:play-services-ads-identifier` | 18.3.0 | 1 | Latest |
| `com.android.installreferrer:installreferrer` | 2.2 | n/a | Latest |

The numbers were taken from Epic's 5.5 and 5.8 release notes (5.5 through a summary, 5.8 verbatim) and from each
library's `aar-metadata.properties`. The notes for 5.6 and 5.7 could not be read, and the engine's Android tooling for
them is assumed to match, not confirmed.

## When the range changes

Update this file, the `UE_VERSIONS` default in `.github/workflows/unreal-build.yml`, `EngineAssociation` in
`Samples/ImmutableSample/ImmutableSample.uproject` (the oldest version), and the README line.
