#!/usr/bin/env bash
# Compiles both plugins against a real engine and runs their Automation tests.
#   unreal-ci.sh <UE_ROOT> <linux|mac|win64|android|ios>
# Every platform packages each plugin with BuildPlugin (compiles the modules, checks the .uplugin).
# linux, mac and win64 also build the sample project's editor and run the "Immutable" Automation tests headless.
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


# ImmutableWallet depends on ImmutableAuth, and BuildPlugin packages one plugin in isolation, so it cannot resolve that
# dependency. Wallet is compiled by the sample editor build below instead (every plugin is symlinked into the sample).
# BuildPlugin packages one plugin in isolation, so it cannot resolve a plugin dependency: ImmutableWallet needs
# ImmutableAuth, and Auth and Audience need ImmutableCommon. (Staging ImmutableCommon in the engine's plugin folder did
# not help: UnrealBuildTool's cached engine rules never list it.) On the host platforms the sample editor build below
# compiles every plugin, because all of them are symlinked into the sample, so BuildPlugin is skipped there.
# NOT VERIFIED on android and ios: this still runs BuildPlugin for Audience and Auth, which is expected to fail
# on the missing ImmutableCommon until those jobs build the sample project instead.
if [ "$HEADLESS" != 1 ]; then
  for PLUGIN in ImmutableAudience ImmutableAuth; do
    echo "::group::BuildPlugin $PLUGIN ($UAT_PLATFORM)"
    "$RUN_UAT" BuildPlugin -Plugin="$REPO/Plugins/$PLUGIN/$PLUGIN.uplugin" -Package="$OUT/$PLUGIN" \
      -TargetPlatforms="$UAT_PLATFORM" -Rocket
    echo "::endgroup::"
  done
fi

[ "$HEADLESS" = 1 ] || exit 0

ln -sfn "$REPO/Plugins" "$SAMPLE/Plugins"
echo "::group::Build ImmutableSampleEditor"
# -NoUBA: 5.8 enables the Unreal Build Accelerator for local builds; in the engine container it hung once and then
# tripped "cross-process rename-while-open" assertions. A 2 to 8 core build gains little from it.
"$BUILD" ImmutableSampleEditor "$UBT_PLATFORM" Development -Project="$SAMPLE/ImmutableSample.uproject" -WaitMutex -NoUBA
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
