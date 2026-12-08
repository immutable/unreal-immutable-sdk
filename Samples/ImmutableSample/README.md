# Immutable sample host project

An empty C++ project that enables the Audience plugin. CI uses it to compile the plugin against a real engine and to
run its in-engine tests (`.github/workflows/unreal-build.yml`). It is not a tutorial game.

The plugin is not copied here. Link it in before building:

```bash
ln -s "$PWD/../../Plugins" Plugins
```

Then open `ImmutableSample.uproject`, or build `ImmutableSampleEditor` with UnrealBuildTool.
