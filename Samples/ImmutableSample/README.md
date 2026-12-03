# Immutable sample host project

An empty C++ project that enables both plugins. CI uses it to compile them against a real engine and to run their
Automation tests (`.github/workflows/unreal-build.yml`). It is not a tutorial game.

The plugins are not copied here. Link them in before building:

```bash
ln -s "$PWD/../../Plugins" Plugins
```

Then open `ImmutableSample.uproject`, or build `ImmutableSampleEditor` with UnrealBuildTool.
