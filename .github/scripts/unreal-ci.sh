#!/usr/bin/env bash
# Compiles ImmutableAudience against a real engine on Linux.
#   unreal-ci.sh <UE_ROOT> audience   builds the sample's editor and Shipping targets, runs the in-engine tests
#   unreal-ci.sh <UE_ROOT> layouts    builds host projects from the release zip, from a clone of this repository,
#                                     and with the v1 Immutable plugin beside Audience (expects dist/ImmutableAudience-*.zip)
# BuildPlugin is not used: building in a host project is what a studio does, and BuildPlugin stumbles on plugins that
# depend on other plugins.
set -euo pipefail

UE_ROOT=${1:?usage: unreal-ci.sh <UE_ROOT> <audience|layouts>}
MODE=${2:?usage: unreal-ci.sh <UE_ROOT> <audience|layouts>}
REPO=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${UE_CI_OUT:-$REPO/ue-ci-out}
SAMPLE=$REPO/Samples/ImmutableSample
BUILD=$UE_ROOT/Engine/Build/BatchFiles/Linux/Build.sh
EDITOR=$UE_ROOT/Engine/Binaries/Linux/UnrealEditor-Cmd

rm -rf "$OUT"; mkdir -p "$OUT"

# 5.8 turns the Unreal Build Accelerator on for local builds. In the engine container its hooks make the engine's clang
# crash in a loop (the job then hangs) or trip "cross-process rename-while-open" assertions, and a 4 to 8 core build
# gains little from it. UnrealBuildTool reads this file from the user config folder and the engine's Saved folder.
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

result() { echo "RESULT $*" | tee -a "$OUT/results.txt"; }

# built <folder> <module>: succeeds when the engine produced that module's library under the folder.
built() { [[ -n $(find "$1" -name "*UnrealEditor-$2.so") ]]; }

# build <project dir> <target> <configuration> <log name>
build() {
  "$BUILD" "$2" Linux "$3" -Project="$1/ImmutableSample.uproject" -WaitMutex -NoUBA 2>&1 | tee "$OUT/$4.log"
}

audience() {
  # The sample finds the plugin through this link, as a studio's project finds it in its Plugins folder.
  ln -sfn "$REPO/Plugins" "$SAMPLE/Plugins"

  echo "::group::Build ImmutableSampleEditor"
  build "$SAMPLE" ImmutableSampleEditor Development editor
  echo "::endgroup::"

  # The game target compiles the code paths that WITH_EDITOR switches off, which the editor build never touches.
  echo "::group::Build ImmutableSample (game, Shipping)"
  build "$SAMPLE" ImmutableSample Shipping shipping
  echo "::endgroup::"

  echo "::group::Automation tests"
  timeout 900 "$EDITOR" "$SAMPLE/ImmutableSample.uproject" \
    -ExecCmds="Automation RunTests Immutable.Audience; Quit" \
    -unattended -nullrhi -nosplash -NoSound -stdout -FullStdOutLogOutput \
    -ReportExportPath="$OUT/report" | tee "$OUT/automation.log" || true
  echo "::endgroup::"

  # The editor's exit code is not a reliable pass or fail, so read the report. Every listed test must have passed (5.8
  # reports them as "succeeded with warnings" because of an engine log line), and fewer than 7 means the plugin did not
  # load, a test file dropped out of the build, or the filter matched nothing.
  python3 - "$OUT/report/index.json" <<'PY'
import json, sys
r = json.load(open(sys.argv[1], encoding="utf-8-sig"))
ok = r.get("succeeded", 0) + r.get("succeededWithWarnings", 0)
bad, not_run, total = r.get("failed", 0), r.get("notRun", 0), len(r.get("tests", []))
print(f"Automation: {ok} passed, {bad} failed, {not_run} not run, {total} reported")
if bad or not_run or ok != total or total < 7:
    sys.exit("Automation tests failed, did not all run, or fewer than the 7 expected ran")
PY
}

# new_host <name> <plugin entries for the .uproject> <module names for Build.cs>: a copy of the sample with its own plugin
# list and dependencies, and no Plugins folder yet.
new_host() {
  HOST=$OUT/hosts/$1
  mkdir -p "$HOST/Plugins"
  cp -R "$SAMPLE/Source" "$HOST/Source"
  cat > "$HOST/ImmutableSample.uproject" <<JSON
{
	"FileVersion": 3,
	"EngineAssociation": "5.5",
	"Modules": [ { "Name": "ImmutableSample", "Type": "Runtime", "LoadingPhase": "Default" } ],
	"Plugins": [ $2 ]
}
JSON
  cat > "$HOST/Source/ImmutableSample/ImmutableSample.Build.cs" <<CS
using UnrealBuildTool;

public class ImmutableSample : ModuleRules
{
	public ImmutableSample(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", $3 });
	}
}
CS
}

# The whole repository as GitHub's Source code (zip) or a clone hands it out: v1 at the root, Audience below it.
copy_repo_into() {
  mkdir -p "$1"
  tar -C "$REPO" --exclude=./.git --exclude=./dist --exclude=./ue-ci-out --exclude=./Samples/ImmutableSample/Plugins -cf - . |
    tar -C "$1" -xf -
}

unzip_audience_into() {
  local zip
  zip=$(ls "$REPO"/dist/ImmutableAudience-*.zip)
  python3 -m zipfile -e "$zip" "$1"
  [[ -f $1/ImmutableAudience/ImmutableAudience.uplugin ]] || { echo "the zip did not unpack to ImmutableAudience/"; return 1; }
}

layouts() {
  local failed=0 v1_ok=0 enable_audience='{ "Name": "ImmutableAudience", "Enabled": true }'
  local enable_v1='{ "Name": "Immutable", "Enabled": true }' disable_v1='{ "Name": "Immutable", "Enabled": false }'

  echo "::group::Audience from the release zip"
  new_host zip "$enable_audience" '"ImmutableAudience"'
  unzip_audience_into "$HOST/Plugins"
  if build "$HOST" ImmutableSampleEditor Development zip && built "$HOST/Plugins" ImmutableAudience; then
    result "zip: Audience built from the release zip"
  else
    echo "::error::Audience did not build from the release zip"; failed=1
  fi
  echo "::endgroup::"

  # Unreal does not look for plugins below a folder that already holds a .uplugin, so a clone of this repository in
  # Plugins/ shows the engine only the v1 plugin at its root. Enabling Audience must therefore fail to find it.
  echo "::group::Clone of the repository in Plugins/: is Audience found?"
  new_host clone "$disable_v1, $enable_audience" '"ImmutableAudience"'
  copy_repo_into "$HOST/Plugins/unreal-immutable-sdk"
  if build "$HOST" ImmutableSampleEditor Development clone; then
    echo "::error::Audience was found inside a clone of the repository"; failed=1
  elif grep -q "Unable to find plugin 'ImmutableAudience'" "$OUT/clone.log"; then
    result "clone: Unreal does not find Audience inside a clone of the repository"
  else
    echo "::error::the clone build failed, but not because Audience was missing"; failed=1
  fi
  echo "::endgroup::"

  # v1 alone first: a failure beside Audience only counts if v1 builds on its own.
  echo "::group::v1 alone (clone of the repository in Plugins/)"
  new_host v1 "$enable_v1" '"Immutable"'
  copy_repo_into "$HOST/Plugins/unreal-immutable-sdk"
  if build "$HOST" ImmutableSampleEditor Development v1; then
    if ! built "$HOST" Immutable; then
      echo "::error::v1 alone reported success but built no Immutable library"; failed=1
    elif built "$HOST" ImmutableAudience; then
      echo "::error::v1 alone built Audience from the clone"; failed=1
    else
      result "v1: v1 builds alone, and the clone loads only v1"
    fi
    v1_ok=1
  else
    echo "::warning::v1 alone does not build on this engine, so the check beside Audience is skipped"
    result "v1: v1 alone does not build on this engine, so v1 beside Audience was not checked"
    v1_ok=0
  fi
  echo "::endgroup::"

  if [[ $v1_ok == 1 ]]; then
    echo "::group::v1 beside Audience (sibling folders)"
    new_host both "$enable_v1, $enable_audience" '"Immutable", "ImmutableAudience"'
    copy_repo_into "$HOST/Plugins/unreal-immutable-sdk"
    unzip_audience_into "$HOST/Plugins"
    if build "$HOST" ImmutableSampleEditor Development both && built "$HOST/Plugins/ImmutableAudience" ImmutableAudience &&
      built "$HOST/Plugins/unreal-immutable-sdk" Immutable; then
      result "both: v1 and Audience build together"
    else
      echo "::error::v1 builds alone but not beside Audience"; failed=1
    fi
    echo "::endgroup::"
  fi
  return "$failed"
}

case "$MODE" in
  audience) audience ;;
  layouts) layouts ;;
  *) echo "unknown mode: $MODE" >&2; exit 2 ;;
esac
