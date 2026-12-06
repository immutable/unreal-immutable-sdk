#!/usr/bin/env bash
# Compiles both plugins against a real engine and runs their Automation tests.
#   unreal-ci.sh <UE_ROOT> <linux|mac|win64|android|ios>
# Every platform builds the sample project, which loads all four plugins. linux, mac and win64 build its editor, run the
# "Immutable" Automation tests headless, and compile the Shipping game target; android packages an APK; ios compiles.
set -euo pipefail

UE_ROOT=${1:?usage: unreal-ci.sh <UE_ROOT> <platform>}
PLATFORM=${2:?usage: unreal-ci.sh <UE_ROOT> <platform>}
REPO=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${UE_CI_OUT:-$REPO/ue-ci-out}
SAMPLE=$REPO/Samples/ImmutableSample

case "$PLATFORM" in
  linux)   RUN_UAT="$UE_ROOT/Engine/Build/BatchFiles/RunUAT.sh"; BUILD="$UE_ROOT/Engine/Build/BatchFiles/Linux/Build.sh"; EDITOR="$UE_ROOT/Engine/Binaries/Linux/UnrealEditor-Cmd"; UAT_PLATFORM=Linux; UBT_PLATFORM=Linux; HEADLESS=1 ;;
  mac)     RUN_UAT="$UE_ROOT/Engine/Build/BatchFiles/RunUAT.sh"; BUILD="$UE_ROOT/Engine/Build/BatchFiles/Mac/Build.sh"; EDITOR="$UE_ROOT/Engine/Binaries/Mac/UnrealEditor-Cmd"; UAT_PLATFORM=Mac; UBT_PLATFORM=Mac; HEADLESS=1 ;;
  win64)   RUN_UAT="$UE_ROOT/Engine/Build/BatchFiles/RunUAT.bat"; BUILD="$UE_ROOT/Engine/Build/BatchFiles/Build.bat"; EDITOR="$UE_ROOT/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"; UAT_PLATFORM=Win64; UBT_PLATFORM=Win64; HEADLESS=1 ;;
  android) RUN_UAT="$UE_ROOT/Engine/Build/BatchFiles/RunUAT.sh"; UAT_PLATFORM=Android; HEADLESS=0 ;;
  ios)     RUN_UAT="$UE_ROOT/Engine/Build/BatchFiles/RunUAT.sh"; UAT_PLATFORM=IOS; HEADLESS=0 ;;
  *) echo "unknown platform: $PLATFORM" >&2; exit 2 ;;
esac

rm -rf "$OUT"; mkdir -p "$OUT"

# 5.8 turns the Unreal Build Accelerator on for local builds. In the engine container its hooks make the engine's
# clang segfault in a loop (the job then hangs, with a million-line log), or trip "cross-process rename-while-open"
# assertions. A 4 to 8 core build gains little from it, so switch it off. UBT reads this file from the user config
# directory (the "Unreal Engine" one; "Epic" is only where it writes traces) and from the engine's Saved folder.
if [ "$PLATFORM" = linux ]; then
  for dir in "${XDG_CONFIG_HOME:-$HOME/.config}/Unreal Engine/UnrealBuildTool" "$UE_ROOT/Engine/Saved/UnrealBuildTool"; do
    mkdir -p "$dir" || continue
    cat > "$dir/BuildConfiguration.xml" <<'XML' || true
<?xml version="1.0" encoding="utf-8" ?>
<Configuration xmlns="https://www.unrealengine.com/BuildConfiguration">
  <BuildConfiguration>
    <bAllowUBAExecutor>false</bAllowUBAExecutor>
    <bAllowUBALocalExecutor>false</bAllowUBALocalExecutor>
  </BuildConfiguration>
</Configuration>
XML
  done
fi


# Every platform builds the sample project, which loads all four plugins (they are symlinked into it). BuildPlugin is
# not used: it packages one plugin in isolation and cannot resolve plugin dependencies (Wallet needs Auth, Auth and
# Audience need Common), and staging a dependency into the engine's plugin folder failed with a RulesError.
ln -sfn "$REPO/Plugins" "$SAMPLE/Plugins"

if [ "$PLATFORM" = android ]; then
  # Compile, cook, stage and package an APK: the UPL merge, Gradle and the Java are only exercised by packaging.
  # NOT VERIFIED: written from the UAT documentation, never run. Needs the Android SDK/NDK set up in the engine.
  echo "::group::Package ImmutableSample (Android)"
  "$RUN_UAT" BuildCookRun -project="$SAMPLE/ImmutableSample.uproject" -platform=Android -clientconfig=Development \
    -build -cook -stage -pak -package -archive -archivedirectory="$OUT/android" -noP4 -utf8output -unattended -NoUBA
  echo "::endgroup::"
  exit 0
fi
if [ "$PLATFORM" = ios ]; then
  # Compile and link the game target for iOS (the Objective-C++ and the frameworks). No cook or ipa: signing needs a
  # provisioning profile the runner may not have. NOT VERIFIED: never run.
  echo "::group::Build ImmutableSample (iOS)"
  "$UE_ROOT/Engine/Build/BatchFiles/Mac/Build.sh" ImmutableSample IOS Development -Project="$SAMPLE/ImmutableSample.uproject" -WaitMutex -NoUBA
  echo "::endgroup::"
  exit 0
fi

echo "::group::Build ImmutableSampleEditor"
# -NoUBA: 5.8 enables the Unreal Build Accelerator for local builds; in the engine container it hung once and then
# tripped "cross-process rename-while-open" assertions. A 2 to 8 core build gains little from it.
"$BUILD" ImmutableSampleEditor "$UBT_PLATFORM" Development -Project="$SAMPLE/ImmutableSample.uproject" -WaitMutex -NoUBA
echo "::endgroup::"

# The game target compiles the non-editor code paths (WITH_EDITOR off), which the editor build never touches.
echo "::group::Build ImmutableSample (game, Shipping)"
"$BUILD" ImmutableSample "$UBT_PLATFORM" Shipping -Project="$SAMPLE/ImmutableSample.uproject" -WaitMutex -NoUBA
echo "::endgroup::"

echo "::group::Automation tests"
"$EDITOR" "$SAMPLE/ImmutableSample.uproject" \
  -ExecCmds="Automation RunTests Immutable; Quit" \
  -unattended -nullrhi -nosplash -NoSound -stdout -FullStdOutLogOutput \
  -ReportExportPath="$OUT/report" | tee "$OUT/automation.log" || true
echo "::endgroup::"
find "$SAMPLE/Saved/imtbl_audience_test" -ls 2>&1 | head -40 || true  # the file store test keeps its folder on failure

# The editor's exit code is not a reliable pass/fail, so read the report. Zero tests run is a failure too:
# it means the plugins did not load or the filter matched nothing.
python3 - "$OUT/report/index.json" <<'PY'
import json, sys
r = json.load(open(sys.argv[1], encoding="utf-8-sig"))
ok, bad, total = r.get("succeeded", 0), r.get("failed", 0), len(r.get("tests", []))
print(f"Automation: {ok} passed, {bad} failed, {total} reported")
if bad or total < 7:
    sys.exit("Automation tests failed, or fewer than the 7 expected ran")
PY
