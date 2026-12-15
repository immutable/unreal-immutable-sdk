#!/usr/bin/env bash
# Compiles ImmutableAudience against a real engine on Linux and Mac. Windows has its own script, unreal-ci.ps1.
#   unreal-ci.sh <UE_ROOT> audience [Linux|Mac]  builds the sample's editor and Shipping targets, runs the in-engine tests
#   unreal-ci.sh <UE_ROOT> sample [Linux|Mac]    compiles Samples/AudienceSample's editor and Shipping targets, and adds
#                                                to the output of the audience run before it
#   unreal-ci.sh <UE_ROOT> layouts                (Linux only) builds host projects from the release zip and from a clone of
#                                                 this repository (expects dist/ImmutableAudience-*.zip)
#   unreal-ci.sh <UE_ROOT> zip [Linux|Mac]       unzips dist/ImmutableAudience-*.zip into a fresh host project (UE_CI_HOST is cpp
#                                                or blueprint), builds its editor and runs the plugin's in-engine tests
#   unreal-ci.sh <UE_ROOT> check [Mac]            prints the engine, Xcode and disk facts, fails if the machine is not ready
#   unreal-ci.sh <UE_ROOT> cleanup [Mac]          stops engine processes left in this checkout
# The platform defaults to the one this runs on. BuildPlugin is not used: building in a host project is what a studio
# does, and BuildPlugin stumbles on plugins that depend on other plugins.
# Environment: UE_CI_OUT (output folder), UE_CI_VERSION (engine version this cell must have, for check),
# UE_CI_PIN (exact engine version, for check), UE_CI_MIN_FREE_GB, UE_CI_BUILD_MINUTES and UE_CI_TEST_MINUTES (Mac
# limits), UE_CI_DEVELOPER_DIR (the Xcode to build with), UE_CI_HOST (zip mode).
set -euo pipefail

UE_ROOT=${1:?usage: unreal-ci.sh <UE_ROOT> <audience|sample|layouts|zip|check|cleanup> [Linux|Mac]}
MODE=${2:?usage: unreal-ci.sh <UE_ROOT> <audience|sample|layouts|zip|check|cleanup> [Linux|Mac]}
PLATFORM=${3:-$(uname -s)}
[[ $PLATFORM != Darwin ]] || PLATFORM=Mac
REPO=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${UE_CI_OUT:-$REPO/ue-ci-out}
SAMPLE=$REPO/Samples/ImmutableSample
APP=$REPO/Samples/AudienceSample
BLUEPRINT=$REPO/Samples/ImmutableBlueprintSample

# Fewer than this many tests means the plugin did not load or a test file dropped out of the build.
MIN_TESTS=7

# Mac builds and tests get a time limit of their own (see run_watched). Linux keeps the job's limit for builds.
case $PLATFORM in
  Linux)
    BUILD=$UE_ROOT/Engine/Build/BatchFiles/Linux/Build.sh
    EDITOR=$UE_ROOT/Engine/Binaries/Linux/UnrealEditor-Cmd
    LIB_EXT=so
    BUILD_SECS=0
    TEST_SECS=900
    ;;
  Mac)
    BUILD=$UE_ROOT/Engine/Build/BatchFiles/Mac/Build.sh
    EDITOR=$UE_ROOT/Engine/Binaries/Mac/UnrealEditor-Cmd
    [[ -x $EDITOR ]] || EDITOR=$UE_ROOT/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor
    LIB_EXT=dylib
    BUILD_SECS=$(( ${UE_CI_BUILD_MINUTES:-30} * 60 ))
    TEST_SECS=$(( ${UE_CI_TEST_MINUTES:-15} * 60 ))
    ;;
  *)
    echo "unsupported platform '$PLATFORM' (Windows uses unreal-ci.ps1)" >&2
    exit 2
    ;;
esac

# An empty variable means "use the machine's selected Xcode". xcode-select is never changed.
[[ -z ${UE_CI_DEVELOPER_DIR:-} ]] || export DEVELOPER_DIR=$UE_CI_DEVELOPER_DIR

case $MODE in
  check | cleanup | sample) mkdir -p "$OUT" ;;
  *) rm -rf "$OUT"; mkdir -p "$OUT" ;;
esac

# 5.8 turns the Unreal Build Accelerator on for local builds. In the engine container its hooks make the engine's clang
# crash in a loop (the job then hangs) or trip "cross-process rename-while-open" assertions, and a 4 to 8 core build
# gains little from it. UnrealBuildTool reads this file from the user config folder and the engine's Saved folder.
# Desktop runners skip the file: it would change the shared engine for every project, so they pass -NoUBA instead.
if [[ $PLATFORM == Linux ]]; then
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

result() { echo "RESULT $*" | tee -a "$OUT/results.txt"; }

# built <folder> <module>: succeeds when the engine produced that module's library under the folder.
built() { [[ -n $(find "$1" -name "*UnrealEditor-$2.$LIB_EXT") ]]; }

# Kills the engine tools that point into this checkout or output folder, so a hung or cancelled job cannot leave them
# running on a shared machine (a build still holding the UnrealBuildTool mutex blocks the next job). Matching by name
# as well as by path keeps it away from this script and the runner. Linux jobs run in a disposable container, and a
# local run never kills an editor or deletes a Saved folder: only a CI run does either.
# shellcheck disable=SC2016  # a sed pattern, not a shell expansion
re_escape() { printf '%s' "$1" | sed 's/[][\.*^$(){}?+|]/\\&/g'; }
sweep() {
  [[ $PLATFORM == Mac && -n ${GITHUB_ACTIONS:-} ]] || return 0
  local pid name pids=""
  for pid in $(pgrep -f -- "$(re_escape "$REPO")|$(re_escape "$OUT")" 2>/dev/null || true); do
    name=$(ps -p "$pid" -o comm= 2>/dev/null) || continue
    case ${name##*/} in
      UnrealEditor* | UnrealBuildTool | ShaderCompileWorker | dotnet | clang | clang++ | ld | CrashReportClient | UnrealLightmass | UnrealPak)
        pids="$pids $pid" ;;
    esac
  done
  [[ -n $pids ]] || return 0
  echo "stopping engine processes left behind:$pids"
  # shellcheck disable=SC2086  # a list of numbers
  kill $pids 2>/dev/null || true
  sleep 5
  # shellcheck disable=SC2086
  kill -9 $pids 2>/dev/null || true
}

# run_watched <seconds> <log> <command...>: macOS has no timeout command. The command runs in its own process group
# (set -m), so past the limit one kill takes it and everything it started. Output goes to the screen and the log.
WATCHED_JOB=""
WATCHED_TIMER=""
run_watched() {
  local secs=$1 log=$2 status=0 marker=$OUT/.timed-out
  shift 2
  rm -f "$marker"
  set -m
  { "$@" 2>&1 | tee "$log"; } &
  WATCHED_JOB=$!
  (
    sleep "$secs"
    kill -0 "$$" 2>/dev/null || exit 0  # the script was killed outright: the group id may belong to someone else by now
    : > "$marker"
    echo "::error::timed out after ${secs}s, killing the run"
    kill -TERM -- "-$WATCHED_JOB" 2>/dev/null || true
    sleep 10
    kill -KILL -- "-$WATCHED_JOB" 2>/dev/null || true
  ) &
  WATCHED_TIMER=$!
  set +m
  wait "$WATCHED_JOB" 2>/dev/null || status=$?
  kill -- "-$WATCHED_TIMER" 2>/dev/null || true
  wait "$WATCHED_TIMER" 2>/dev/null || true
  WATCHED_JOB=""
  WATCHED_TIMER=""
  if [[ -e $marker ]]; then
    rm -f "$marker"
    status=124
  fi
  return "$status"
}

# The job was cancelled or the script is leaving: take the running command with it.
stop_watched() {
  [[ -z $WATCHED_TIMER ]] || kill -- "-$WATCHED_TIMER" 2>/dev/null || true
  [[ -z $WATCHED_JOB ]] || kill -TERM -- "-$WATCHED_JOB" 2>/dev/null || true
  sweep || true
}

# run <seconds> <log> <command...>: 0 seconds means no limit.
run() {
  local secs=$1 log=$2
  shift 2
  if (( secs <= 0 )); then
    "$@" 2>&1 | tee "$log"
  elif [[ $PLATFORM == Linux ]]; then
    timeout "$secs" "$@" 2>&1 | tee "$log"
  else
    run_watched "$secs" "$log" "$@"
  fi
}

# build <project dir> <target> <configuration> <log name> [project name]
build() {
  run "$BUILD_SECS" "$OUT/$4.log" "$BUILD" "$2" "$PLATFORM" "$3" -Project="$1/${5:-ImmutableSample}.uproject" -WaitMutex -NoUBA
}

# run_tests <.uproject>: the editor's exit code is not a reliable pass or fail, so check_report decides.
run_tests() {
  echo "::group::Automation tests"
  run "$TEST_SECS" "$OUT/automation.log" "$EDITOR" "$1" \
    -ExecCmds="Automation RunTests Immutable.Audience; Quit" \
    -unattended -nullrhi -nosplash -NoSound -stdout -FullStdOutLogOutput \
    -ReportExportPath="$OUT/report" || true
  cp -R "$(dirname "$1")/Saved/Logs" "$OUT/engine-logs" 2>/dev/null || true
  echo "::endgroup::"
  check_report
}

# Every listed test must have passed (5.8 reports them as "succeeded with warnings" because of an engine log line), and
# fewer than MIN_TESTS means the plugin did not load, a test file dropped out of the build, or the filter matched nothing.
check_report() {
  python3 - "$OUT/report/index.json" "$MIN_TESTS" <<'PY' | tee -a "$OUT/results.txt"
import json, sys
r = json.load(open(sys.argv[1], encoding="utf-8-sig"))
minimum = int(sys.argv[2])
ok = r.get("succeeded", 0) + r.get("succeededWithWarnings", 0)
bad, not_run, total = r.get("failed", 0), r.get("notRun", 0), len(r.get("tests", []))
print(f"RESULT Automation: {ok} passed, {bad} failed, {not_run} not run, {total} reported")
if bad or not_run or ok != total or total < minimum:
    sys.exit(f"Automation tests failed, did not all run, or fewer than the {minimum} expected ran")
PY
}

# The checkout's build output from an earlier job must not reach this one. Desktop machines keep their workspace.
clean_outputs() {
  [[ $PLATFORM == Linux || -z ${GITHUB_ACTIONS:-} ]] && return 0
  rm -rf "$SAMPLE"/{Intermediate,Binaries,Saved,DerivedDataCache} "$APP"/{Intermediate,Binaries,Saved,DerivedDataCache} \
    "$REPO"/Plugins/*/{Intermediate,Binaries}
}

audience() {
  if [[ $PLATFORM == Mac ]]; then
    trap stop_watched EXIT
    trap 'exit 143' INT TERM
    sweep
  fi
  clean_outputs

  # The sample finds the plugin through this link, as a studio's project finds it in its Plugins folder.
  ln -sfn "$REPO/Plugins" "$SAMPLE/Plugins"

  echo "::group::Build ImmutableSampleEditor"
  build "$SAMPLE" ImmutableSampleEditor Development editor
  echo "::endgroup::"

  # The game target compiles the code paths that WITH_EDITOR switches off, which the editor build never touches.
  echo "::group::Build ImmutableSample (game, Shipping)"
  build "$SAMPLE" ImmutableSample Shipping shipping
  echo "::endgroup::"

  run_tests "$SAMPLE/ImmutableSample.uproject"
}

# Prints what the job depends on and fails, naming each problem, when the machine is not ready.
check() {
  local failed=0 file=$UE_ROOT/Engine/Build/Build.version summary=${GITHUB_STEP_SUMMARY:-/dev/null}
  local major minor patch branch changelist version free
  fact() { echo "$1: $2"; echo "- $1: $2" >> "$summary"; }
  problem() { echo "::error::$*"; echo "- PROBLEM: $*" >> "$summary"; failed=1; }
  json_field() { sed -n "s/.*\"$1\"[[:space:]]*:[[:space:]]*\"\{0,1\}\([^\",}]*\)\"\{0,1\}.*/\1/p" "$file" | head -n 1; }

  echo "### Runner check ($PLATFORM, engine ${UE_CI_VERSION:-unspecified})" >> "$summary"
  fact "Engine root" "$UE_ROOT"
  if [[ ! -f $file ]]; then
    problem "no Engine/Build/Build.version under $UE_ROOT: is the engine root variable right and the engine installed?"
  else
    major=$(json_field MajorVersion); minor=$(json_field MinorVersion); patch=$(json_field PatchVersion)
    branch=$(json_field BranchName); changelist=$(json_field Changelist)
    version=$major.$minor.$patch
    fact "Engine Build.version" "$version (branch $branch, changelist $changelist)"
    if [[ -n ${UE_CI_VERSION:-} && $major.$minor != "$UE_CI_VERSION" ]]; then
      problem "this cell is for engine $UE_CI_VERSION but $UE_ROOT holds $major.$minor"
    fi
    if [[ -n ${UE_CI_PIN:-} && $version != "$UE_CI_PIN" && $version != "$UE_CI_PIN".* ]]; then
      problem "the engine is $version but the pinned version is $UE_CI_PIN (did the Epic Launcher update it?)"
    fi
  fi
  [[ -f $BUILD ]] || problem "build script missing: $BUILD"
  [[ -x $EDITOR ]] || problem "editor binary missing: $EDITOR"
  fact "Editor binary" "$EDITOR"

  if [[ $PLATFORM == Mac ]]; then
    if xcodebuild -version > "$OUT/xcode.txt" 2>&1; then
      fact "Xcode" "$(tr '\n' ' ' < "$OUT/xcode.txt")(DEVELOPER_DIR=${DEVELOPER_DIR:-unset}, clang: $(xcrun --find clang 2>&1))"
    else
      problem "xcodebuild failed: $(tr '\n' ' ' < "$OUT/xcode.txt")Xcode apps in /Applications: $(compgen -G '/Applications/Xcode*.app' | tr '\n' ' ')(none if empty). If the active developer directory is wrong, run xcode-select -s on the runner, or set the UE_MAC_DEVELOPER_DIR repository variable to the Xcode developer folder, for example /Applications/Xcode.app/Contents/Developer"
    fi
    fact "macOS" "$(sw_vers -productVersion) on $(uname -m)"
  fi
  command -v python3 > /dev/null || problem "python3 is missing (the test report is read with it)"

  free=$(df -Pk "$REPO" | awk 'NR == 2 { printf "%d", $4 / 1048576 }')
  free=${free:-0}
  fact "Free disk" "$free GB (needs ${UE_CI_MIN_FREE_GB:-10})"
  (( free >= ${UE_CI_MIN_FREE_GB:-10} )) || problem "only $free GB free, at least ${UE_CI_MIN_FREE_GB:-10} needed"
  return "$failed"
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

# The one release zip in dist/.
release_zip() {
  local zips=("$REPO"/dist/ImmutableAudience-*.zip)
  if (( ${#zips[@]} != 1 )) || [[ ! -f ${zips[0]} ]]; then
    echo "expected one dist/ImmutableAudience-*.zip, found: ${zips[*]}" >&2
    return 1
  fi
  echo "${zips[0]}"
}

unzip_audience_into() {
  local zip
  zip=$(release_zip)
  python3 -m zipfile -e "$zip" "$1"
  [[ -f $1/ImmutableAudience/ImmutableAudience.uplugin ]] || { echo "the zip did not unpack to ImmutableAudience/"; return 1; }
}

layouts() {
  local failed=0 enable_audience='{ "Name": "ImmutableAudience", "Enabled": true }'
  local disable_v1='{ "Name": "Immutable", "Enabled": false }'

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
  return "$failed"
}

# zip_facts <zip>: fails unless the zip has one top folder, ImmutableAudience/, holding the .uplugin. Prints the file
# count and the start of the SHA-256.
zip_facts() {
  python3 - "$1" <<'PY'
import hashlib, sys, zipfile
names = [n for n in zipfile.ZipFile(sys.argv[1]).namelist() if not n.endswith("/")]
tops = sorted({n.split("/")[0] for n in names})
if tops != ["ImmutableAudience"]:
    sys.exit(f"the zip must have one top folder, ImmutableAudience/, not {tops}")
if "ImmutableAudience/ImmutableAudience.uplugin" not in names:
    sys.exit("ImmutableAudience/ImmutableAudience.uplugin is missing from the zip")
print(len(names), hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest()[:16])
PY
}

# zip: the release zip in dist/ goes into a fresh host project, as a studio unzips it into Plugins/, and that project's
# editor is built and tested. cpp is Samples/ImmutableSample. blueprint is Samples/ImmutableBlueprintSample, which has no
# Source folder: UnrealBuildTool sees the enabled code plugin and writes a temporary ImmutableBlueprintSampleEditor target.
# The engine's own UnrealEditor target is not used: it also tried to build an engine plugin module (CaptureDataUtils) that
# the Launcher install ships no binary for, and failed to link it inside the engine folder.
zip_test() {
  local kind=${UE_CI_HOST:-} src project target zip facts count
  case $kind in
    cpp) src=$SAMPLE project=ImmutableSample target=ImmutableSampleEditor ;;
    blueprint) src=$BLUEPRINT project=ImmutableBlueprintSample target=ImmutableBlueprintSampleEditor ;;
    *) echo "UE_CI_HOST must be cpp or blueprint, not '$kind'" >&2; return 2 ;;
  esac
  if [[ $PLATFORM == Mac ]]; then
    trap stop_watched EXIT
    trap 'exit 143' INT TERM
    sweep
  fi

  zip=$(release_zip)
  facts=$(zip_facts "$zip")
  HOST=$OUT/hosts/$kind
  mkdir -p "$HOST"
  tar -C "$src" --exclude=./Plugins --exclude=./Binaries --exclude=./Intermediate --exclude=./Saved \
    --exclude=./DerivedDataCache -cf - . | tar -C "$HOST" -xf -
  mkdir -p "$HOST/Plugins"
  unzip_audience_into "$HOST/Plugins"
  count=$(find "$HOST/Plugins/ImmutableAudience" -type f | wc -l | tr -d ' ')
  [[ $count == "${facts%% *}" ]] || { echo "::error::the zip lists ${facts%% *} files but $count were unpacked"; return 1; }
  result "zip: $(basename "$zip"), $count files in Plugins/ImmutableAudience, sha256 ${facts#* }"

  echo "::group::Build $target ($kind host)"
  build "$HOST" "$target" Development "$kind-editor" "$project"
  echo "::endgroup::"
  built "$HOST/Plugins" ImmutableAudience || { echo "::error::the editor build made no ImmutableAudience library"; return 1; }
  result "$kind host: editor built with the plugin from the zip"

  run_tests "$HOST/$project.uproject"
}

# sample: Samples/AudienceSample, the game that has a button for every Audience call. Compile only: nothing runs it here.
# It adds to the output folder of the audience run before it in the same job.
build_sample() {
  run "$BUILD_SECS" "$OUT/$3.log" "$BUILD" "$1" "$PLATFORM" "$2" -Project="$APP/AudienceSample.uproject" -WaitMutex -NoUBA
}

sample() {
  if [[ $PLATFORM == Mac ]]; then
    trap stop_watched EXIT
    trap 'exit 143' INT TERM
    sweep
  fi
  clean_outputs
  ln -sfn "$REPO/Plugins" "$APP/Plugins"

  echo "::group::Build AudienceSampleEditor"
  build_sample AudienceSampleEditor Development sample-editor
  echo "::endgroup::"
  built "$APP" AudienceSample || { echo "::error::the sample's editor build made no AudienceSample library"; return 1; }
  result "sample: AudienceSampleEditor built"

  # Shipping, as for the host project above: the strictest configuration, with engine logging compiled out.
  echo "::group::Build AudienceSample (game, Shipping)"
  build_sample AudienceSample Shipping sample-shipping
  echo "::endgroup::"
  result "sample: AudienceSample game target (Shipping) built"
}

case "$MODE" in
  audience) audience ;;
  layouts)
    [[ $PLATFORM == Linux ]] || { echo "layouts runs on Linux only" >&2; exit 2; }
    layouts ;;
  zip) zip_test ;;
  sample) sample ;;
  check) check ;;
  cleanup) sweep ;;
  *) echo "unknown mode: $MODE" >&2; exit 2 ;;
esac
