# Immutable Blueprint sample host project

An empty Blueprint-only project (no `Source` folder) that enables the Audience plugin. The manual "Unreal Audience zip
test" workflow (`.github/workflows/unreal-zip-test.yml`) unzips the release zip into it, builds the editor and runs the
plugin's in-engine tests, to check that a Blueprint-only studio can install the zip. It is not a tutorial game.

Unzip `ImmutableAudience-<version>.zip` into a `Plugins` folder here. UnrealBuildTool sees that the project has no code
but enables a code plugin, writes its own `ImmutableBlueprintSampleEditor` target under `Intermediate/Source`, and builds
the plugin with it:

```
Build.bat ImmutableBlueprintSampleEditor Win64 Development -Project=<path>\ImmutableBlueprintSample.uproject
```

The engine's own `UnrealEditor` target does not work here: it also tries to build engine plugin modules.
