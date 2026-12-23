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
#   unreal-ci.sh <UE_ROOT> e2e [Linux|Mac]        runs the sample game built by the sample mode, with no window, against the production
#                                                 API with a key from a test project (AUDIENCE_TEST_PUBLISHABLE_KEY, AUDIENCE_TEST_BASE_URL)
#   unreal-ci.sh <UE_ROOT> android Mac            installs the Android SDK and NDK the engine asks for (kept between runs in the runner's
#                                                 tool cache), packages Samples/AudienceSample for Android with mobile attribution off and
#                                                 on, checks what each APK holds, then compares the size of an empty game without the
#                                                 plugin, with it and with it plus attribution (ANDROID_PLUGIN_SIZE_LIMIT_MB, in the
#                                                 workflow). Every package is a release build signed with a throwaway key. Needs a JDK 17
#                                                 and the engine's Android component.
# The platform defaults to the one this runs on. BuildPlugin is not used: building in a host project is what a studio
# does, and BuildPlugin stumbles on plugins that depend on other plugins.
# Environment: UE_CI_OUT (output folder), RUNNER_TOOL_CACHE (where the Android SDK is kept, android mode),
# UE_CI_VERSION (engine version this cell must have, for check), UE_CI_PIN (exact engine version, for check), UE_CI_MIN_FREE_GB, UE_CI_BUILD_MINUTES and UE_CI_TEST_MINUTES (Mac
# limits), UE_CI_DEVELOPER_DIR (the Xcode to build with), UE_CI_HOST (zip mode).
set -euo pipefail

UE_ROOT=${1:?usage: unreal-ci.sh <UE_ROOT> <audience|sample|e2e|android|layouts|zip|check|cleanup> [Linux|Mac]}
MODE=${2:?usage: unreal-ci.sh <UE_ROOT> <audience|sample|e2e|android|layouts|zip|check|cleanup> [Linux|Mac]}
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
  check | cleanup | sample | e2e) mkdir -p "$OUT" ;;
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

# sample: Samples/AudienceSample, the game that has a button for every Audience call. Compile only: e2e below runs it.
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

# scrub_key: deletes every file under the output folder that holds the key. The key is read from the environment, never
# from an argument. Fails closed: a file that cannot be read counts as a leak, because it would be uploaded unchecked.
scrub_key() {
  python3 - "$OUT" <<'PY'
import os, pathlib, sys
key = os.environ.get("AUDIENCE_TEST_PUBLISHABLE_KEY", "").strip().encode()
out = pathlib.Path(sys.argv[1])
if not key or not out.is_dir():
    sys.exit(0)
leaked = []
for p in sorted(out.rglob("*")):
    try:
        if not p.is_file() or key not in p.read_bytes():
            continue
    except OSError:
        pass
    p.unlink()
    leaked.append(str(p.relative_to(out)))
if leaked:
    sys.exit("::error::the publishable key was found in, or could not be checked in, " + ", ".join(leaked) + ": deleted before upload")
PY
}

# e2e: runs the game the sample mode built, as a -game launch with no window, against the production API with a publishable
# key from a test project, in test mode so its events are flagged as test events. The game makes every Audience call and
# ends with exit code 0 only if each step passed (see AudienceSampleE2E.h). It adds to the output folder of the sample run
# before it in the same job.
# AUDIENCE_TEST_PUBLISHABLE_KEY: the key. Only the environment carries it, so it is never on a command line or in a process
#   list. Empty means the run has no secret (a Dependabot pull request): it is skipped and the step passes, unless
#   AUDIENCE_E2E_REQUIRE_KEY is true, which the workflow sets for every event but pull_request, where a missing secret
#   must not look like a pass.
# AUDIENCE_TEST_BASE_URL: must be exactly the production API. It is checked before the game starts, so a typo or an empty
#   value can never send the key anywhere else.
# UE_CI_E2E_MINUTES: the time limit, 5 by default.
E2E_BASE_URL=https://api.immutable.com
e2e() {
  local key=${AUDIENCE_TEST_PUBLISHABLE_KEY:-}
  if [[ -z ${key//[[:space:]]/} ]]; then
    if [[ ${AUDIENCE_E2E_REQUIRE_KEY:-} == true ]]; then
      echo "::error::AUDIENCE_TEST_PUBLISHABLE_KEY is empty: the secret is missing or not shared with this run"
      return 1
    fi
    echo "::notice::AUDIENCE_TEST_PUBLISHABLE_KEY is empty (a Dependabot pull request has no secrets), so the sample's end to end run was skipped"
    result "e2e: skipped, no key"
    return 0
  fi
  if [[ ${AUDIENCE_TEST_BASE_URL:-} != "$E2E_BASE_URL" ]]; then
    echo "::error::AUDIENCE_TEST_BASE_URL must be $E2E_BASE_URL (the production API), not '${AUDIENCE_TEST_BASE_URL:-}'"
    return 1
  fi
  local minutes=${UE_CI_E2E_MINUTES:-5}
  if [[ ! $minutes =~ ^[1-9][0-9]*$ ]]; then
    echo "::error::UE_CI_E2E_MINUTES must be a whole number of minutes, at least 1, not '$minutes'"
    return 1
  fi
  # Also when the job is stopped or the script fails: the upload step still runs, so nothing may be left in the output
  # folder that holds the key.
  if [[ $PLATFORM == Mac ]]; then
    trap 'stop_watched; scrub_key || true' EXIT
    trap 'exit 143' INT TERM
    sweep
  else
    trap 'scrub_key || true' EXIT
  fi
  built "$APP" AudienceSample || { echo "::error::the sample is not built: run the sample mode first"; return 1; }

  local status=0
  echo "::group::Run AudienceSample (-game, no window)"
  run $(( minutes * 60 )) "$OUT/e2e.log" "$EDITOR" "$APP/AudienceSample.uproject" -game -AudienceE2E \
    "-AudienceBaseUrl=$AUDIENCE_TEST_BASE_URL" -AudienceTestMode=true \
    -nullrhi -unattended -nosplash -NoSound -stdout -FullStdOutLogOutput || status=$?
  echo "::endgroup::"

  # Before anything is read out of the log or uploaded.
  scrub_key

  # The log must hold a summary line that says pass, the number of steps the summary counts and no step line that says
  # fail, both flushes and the last shutdown must have passed, and the game must have exited with 0.
  python3 - "$OUT/e2e.log" "$status" <<'PY' | tee -a "$OUT/results.txt"
import re, sys
try:
    text = open(sys.argv[1], encoding="utf-8", errors="replace").read()
except FileNotFoundError:
    text = ""
status = int(sys.argv[2])
steps = re.findall(r"AUDIENCE_E2E step=(\S+) result=(pass|fail) detail=(.*)", text)
summary = re.findall(r"AUDIENCE_E2E summary result=(pass|fail) steps=(\d+) failed=\d+", text)
for name, outcome, detail in steps:
    detail = detail.strip()
    print(f"RESULT e2e: {name} {'FAIL' if outcome == 'fail' else 'pass'}" + (f" ({detail})" if detail else ""))
problems = []
if status == 124:
    problems.append("the game did not finish within the time limit and was killed")
elif status != 0:
    problems.append(f"the game exited with status {status}")
if not summary:
    problems.append("the log has no AUDIENCE_E2E summary line: the game crashed, hung or never ran the sequence")
else:
    if summary[-1][0] != "pass":
        problems.append("the summary says fail")
    if int(summary[-1][1]) != len(steps):
        problems.append(f"the summary counts {summary[-1][1]} steps but the log shows {len(steps)}")
    passed = {name for name, outcome, _ in steps if outcome == "pass"}
    missing = [name for name in ("cpp.flush", "bp.flush", "bp.shutdown") if name not in passed]
    if missing:
        problems.append("steps that did not pass or did not run: " + ", ".join(missing))
failed = [name for name, outcome, _ in steps if outcome == "fail"]
if failed:
    problems.append("failed steps: " + ", ".join(failed))
if problems:
    print("RESULT e2e: FAIL, " + "; ".join(problems))
    sys.exit("e2e failed: " + "; ".join(problems))
print(f"RESULT e2e: {len(steps)} steps passed")
PY
}

# android: the Android half of the plugin, packaged for real. UAT BuildCookRun runs the UPL, compiles the Java and runs
# Gradle, which a compile-only check would not. Everything runs in this one invocation, so the engine is compiled for
# Android once. The engine's own Android_SDK.json says which SDK, build tools, CMake and NDK it wants.
CMDLINE_TOOLS_URL=https://dl.google.com/android/repository/commandlinetools-mac-11076708_latest.zip
CMDLINE_TOOLS_SHA256=7bc5c72ba0275c80a8f19684fb92793b83a6b5c94d4d179fc5988930282d7e64
CMDLINE_TOOLS_SHA1=37fb7dd41005b3b4ca6ea48ac27074b6fc4e3236
ANDROID_BUILD_TOOLS=""
APK=""

# android_jdk: sets JAVA_HOME to a JDK 17. The engine reads JAVA_HOME/release, and its Gradle project is written for 17.
# The JAVA_HOME already set wins when it is a 17, then whatever macOS lists as 17 (brew's temurin@17 installs there).
android_jdk() {
  local dir
  for dir in "${JAVA_HOME:-}" "$(/usr/libexec/java_home -v 17 2> /dev/null || true)"; do
    [[ -n $dir && -x $dir/bin/javac && -x $dir/bin/keytool ]] || continue
    if grep -q '^JAVA_VERSION="17\.' "$dir/release" 2> /dev/null; then
      export JAVA_HOME=$dir
      export PATH=$dir/bin:$PATH
      return 0
    fi
  done
  echo "::error::no JDK 17 found. Install one, for example: brew install --cask temurin@17 (JAVA_HOME was '${JAVA_HOME:-unset}')"
  return 1
}

# sha_check <algorithm 1|256> <expected> <file>
sha_check() { echo "$2  $3" | shasum -a "$1" -c - > /dev/null; }

android_sdk() {
  local json=$UE_ROOT/Engine/Config/Android/Android_SDK.json versions platforms cmake ndk sdk zip sdkmanager cache
  [[ -f $json ]] || { echo "::error::$json is missing, so this engine has no Android support files"; return 1; }
  android_jdk || return 1
  # The file is not strict JSON in every engine version (comments, trailing commas), so each value is read by name.
  versions=$(python3 - "$json" <<'PY'
import re, sys
text = open(sys.argv[1], encoding="utf-8-sig").read()
found = []
for key in ("platforms", "build-tools", "cmake", "ndk"):
    m = re.search(r'^\s*"' + re.escape(key) + r'"\s*:\s*"([^"]+)"', text, re.M)
    if not m:
        sys.exit(1)
    found.append(m.group(1))
print(*found)
PY
  ) || { echo "::error::$json does not list platforms, build-tools, cmake and ndk. It reads:"; cat "$json"; return 1; }
  read -r platforms ANDROID_BUILD_TOOLS cmake ndk <<< "$versions"

  # The SDK is about 3 GB, so a self-hosted runner keeps it between runs, one folder per set of versions.
  cache=${RUNNER_TOOL_CACHE:-$HOME/.cache}/immutable-audience-android
  sdk=$cache/sdk-$platforms-$ANDROID_BUILD_TOOLS-$cmake-$ndk
  sdkmanager=$sdk/cmdline-tools/latest/bin/sdkmanager
  # sdkmanager and Gradle would otherwise write to ~/.android and ~/.gradle.
  mkdir -p "$cache/gradle-home" "$OUT/android-user-home"
  export GRADLE_USER_HOME=$cache/gradle-home ANDROID_USER_HOME=$OUT/android-user-home

  if [[ ! -f $sdk/.ready ]]; then
    if [[ ! -x $sdkmanager ]]; then
      zip=$OUT/cmdline-tools.zip
      curl -fsSL --retry 3 -o "$zip" "$CMDLINE_TOOLS_URL"
      sha_check 256 "$CMDLINE_TOOLS_SHA256" "$zip" || { echo "::error::the Android command line tools download does not match its SHA-256"; return 1; }
      sha_check 1 "$CMDLINE_TOOLS_SHA1" "$zip" || { echo "::error::the Android command line tools download does not match Google's SHA-1"; return 1; }
      mkdir -p "$sdk/cmdline-tools"
      rm -rf "$sdk/cmdline-tools/unpack" "$sdk/cmdline-tools/latest"
      unzip -q "$zip" -d "$sdk/cmdline-tools/unpack"
      mv "$sdk/cmdline-tools/unpack/cmdline-tools" "$sdk/cmdline-tools/latest"
      rm -rf "$sdk/cmdline-tools/unpack" "$zip"
    fi
    # yes is cut off when sdkmanager has read enough, which pipefail would count as a failure.
    yes | "$sdkmanager" --sdk_root="$sdk" --licenses > "$OUT/android-licenses.log" 2>&1 || true
    # sdkmanager checks each package's SHA-1 against the repository list it downloads over https.
    "$sdkmanager" --sdk_root="$sdk" "platform-tools" "platforms;$platforms" "build-tools;$ANDROID_BUILD_TOOLS" "cmake;$cmake" "ndk;$ndk" \
      > "$OUT/android-sdk.log" 2>&1 || { tail -n 20 "$OUT/android-sdk.log"; echo "::error::sdkmanager could not install the Android packages"; return 1; }
    local missing=0 dir
    for dir in platform-tools "platforms/$platforms" "build-tools/$ANDROID_BUILD_TOOLS" "cmake/$cmake" "ndk/$ndk"; do
      [[ -d $sdk/$dir ]] || { echo "::error::$sdk/$dir is missing after the install"; missing=1; }
    done
    (( missing == 0 )) || return 1
    : > "$sdk/.ready"
  fi

  # A runner may carry another SDK in these.
  unset ANDROID_SDK_HOME
  export ANDROID_HOME=$sdk ANDROID_SDK_ROOT=$sdk NDKROOT=$sdk/ndk/$ndk NDK_ROOT=$sdk/ndk/$ndk
  export PATH=$sdk/platform-tools:$PATH
  result "android sdk: $platforms, build-tools $ANDROID_BUILD_TOOLS, cmake $cmake, ndk $ndk, $(javac -version 2>&1)"
}

# android_signing <project dir>: a throwaway release key for the project, so the -distribution package signs and R8 runs.
# PKCS12 keys must share the keystore password, so one random value is both. It is only ever in the project's ini, which
# the script puts back on exit.
android_signing() {
  local dir=$1 store=ci-release.keystore pass
  [[ ! -f $dir/Build/Android/$store ]] || return 0
  pass=$(openssl rand -hex 16)
  [[ -z ${GITHUB_ACTIONS:-} ]] || echo "::add-mask::$pass"
  mkdir -p "$dir/Build/Android" "$dir/Config"
  AUDIENCE_CI_KEY_PASS=$pass keytool -genkeypair -keystore "$dir/Build/Android/$store" -alias audienceci -keyalg RSA -keysize 2048 \
    -validity 2 -dname "CN=Audience CI, O=CI" -storetype PKCS12 \
    -storepass:env AUDIENCE_CI_KEY_PASS -keypass:env AUDIENCE_CI_KEY_PASS > /dev/null 2>&1 \
    || { echo "::error::keytool could not make the CI signing key"; return 1; }
  printf '\n[/Script/AndroidRuntimeSettings.AndroidRuntimeSettings]\nKeyStore=%s\nKeyAlias=audienceci\nKeyStorePassword=%s\nKeyPassword=%s\n' \
    "$store" "$pass" "$pass" >> "$dir/Config/DefaultEngine.ini"
}

# android_package <project dir> <project name> <log name>: sets APK to the one game package UAT archived. A release build
# (-distribution), so Gradle runs R8 and the UPL's keep rule for the plugin's classes is tested.
android_package() {
  local dir=$1 name=$2 log=$3 dest=$OUT/android-$3 found
  # The generated Gradle project, manifest and copied Java depend on the attribution setting, so never reuse them.
  rm -rf "$dest" "$dir/Intermediate/Android"
  android_signing "$dir"
  echo "::group::Package $name for Android (Shipping, distribution)"
  run 0 "$OUT/$log.log" "$UE_ROOT/Engine/Build/BatchFiles/RunUAT.sh" BuildCookRun \
    -project="$dir/$name.uproject" -noP4 -utf8output -unattended -platform=Android -cookflavor=ASTC -clientconfig=Shipping \
    -build -cook -stage -package -distribution -archive -archivedirectory="$dest"
  echo "::endgroup::"
  # 5.8 also archives an AFS_ helper APK.
  found=$(find "$dest" -name "$name-Android-*.apk")
  if [[ -z $found || $found == *$'\n'* ]]; then
    echo "::error::expected one $name-Android-*.apk under $dest, found: ${found:-none}"
    return 1
  fi
  APK=$found
}

# set_attribution <DefaultGame.ini> <True|False>: puts bEnableMobileAttribution under the plugin's settings section. The
# UPL reads it from the project's Game config when the APK is built.
set_attribution() {
  local ini=$1 value=$2 section='[/Script/ImmutableAudience.ImmutableAudienceSettings]'
  touch "$ini"
  grep -qxF "$section" "$ini" || printf '\n%s\n' "$section" >> "$ini"
  awk -v section="$section" -v value="$value" '
    $0 == section { print; print "bEnableMobileAttribution=" value; next }
    /^bEnableMobileAttribution=/ { next }
    { print }' "$ini" > "$ini.new" && mv "$ini.new" "$ini"
  grep -qx "bEnableMobileAttribution=$value" "$ini" || { echo "::error::could not set bEnableMobileAttribution in $ini"; return 1; }
}

# in_dex <apk> <text>: how many times the text appears in the APK's dex files. A class name keeps its text unless the
# class was renamed, and the plugin's classes are kept by name (see the UPL).
in_dex() { unzip -p "$1" 'classes*.dex' | grep -aFc "$2" || true; }

# dex_methods <apk> <class descriptor>: the member names dexdump lists for that one class. A plain text search would
# also match the same name in any other class.
dex_methods() {
  local tmp dex
  tmp=$(mktemp -d "$OUT/dex.XXXXXX")
  unzip -q -o "$1" 'classes*.dex' -d "$tmp"
  for dex in "$tmp"/classes*.dex; do "$ANDROID_HOME/build-tools/$ANDROID_BUILD_TOOLS/dexdump" "$dex"; done 2> /dev/null \
    | LC_ALL=C awk -v want="'$2'" '/Class descriptor/ { inside = index($0, want) > 0 }
        inside && /^ +name +: / { sub(/^ +name +: \047/, ""); sub(/\047.*/, ""); print }' || true
  rm -rf "$tmp"
}

# android_check <apk> <on|off> <project dir>: what the UPL promised is in the APK, or is not.
android_check() {
  local apk=$1 want=$2 dir=$3 failed=0 permissions gradle
  permissions=$("$ANDROID_HOME/build-tools/$ANDROID_BUILD_TOOLS/aapt2" dump permissions "$apk")
  printf '%s\n' "$permissions" > "$OUT/permissions-$want.txt"
  gradle=$(find "$dir/Intermediate/Android" -path '*gradle/app/buildAdditions.gradle' 2> /dev/null | head -n 1)
  if (( $(in_dex "$apk" 'Lcom/immutable/audience/AudienceAdIdFiles;') == 0 )); then
    echo "::error::AudienceAdIdFiles is not in the $want APK: the Java is missing or was removed by minification"; failed=1
  fi
  # The C++ calls these by name through JNI, so a release build that renames or drops one breaks Android at run time.
  local methods method
  methods=$(dex_methods "$apk" 'Lcom/immutable/audience/AudienceAdIdFiles;')
  for method in readReferrer readGaid deleteNamed refresh; do
    grep -qx "$method" <<< "$methods" || { echo "::error::AudienceAdIdFiles.$method is not in the $want APK: minification removed or renamed it"; failed=1; }
  done
  if [[ $want == on ]]; then
    grep -qF 'com.google.android.gms.permission.AD_ID' <<< "$permissions" || { echo "::error::the attribution APK has no AD_ID permission"; failed=1; }
    (( $(in_dex "$apk" 'Lcom/immutable/audience/AudienceAttribution;') > 0 )) || { echo "::error::AudienceAttribution is not in the attribution APK"; failed=1; }
    if [[ -n $gradle ]] && ! { grep -qF 'com.android.installreferrer:installreferrer' "$gradle" && grep -qF 'play-services-ads-identifier' "$gradle"; }; then
      echo "::error::the two Play dependencies are not in $gradle"; failed=1
    fi
  else
    if grep -qF 'com.google.android.gms.permission.AD_ID' <<< "$permissions"; then
      echo "::error::the APK with attribution off has the AD_ID permission. Permissions:"; echo "$permissions"; failed=1
    fi
    (( $(in_dex "$apk" 'Lcom/immutable/audience/AudienceAttribution;') == 0 )) || { echo "::error::AudienceAttribution is in the APK with attribution off"; failed=1; }
    if [[ -n $gradle ]] && grep -qE 'installreferrer|play-services-ads-identifier' "$gradle"; then
      echo "::error::a Play dependency is in $gradle with attribution off"; failed=1
    fi
  fi
  [[ -n $gradle ]] || echo "::warning::no buildAdditions.gradle found under $dir/Intermediate/Android, so the Play dependencies were not checked"
  return "$failed"
}

# android_probe <name> <none|plugin|attribution>: the empty game of Samples/ImmutableSample, packaged without the plugin,
# with it, or with it and mobile attribution on. Sets HOST.
android_probe() {
  local name=$1 kind=$2
  case $kind in
    none) new_host "$name" "" "" ;;
    plugin | attribution) new_host "$name" '{ "Name": "ImmutableAudience", "Enabled": true }' '"ImmutableAudience"' ;;
  esac
  mkdir -p "$HOST/Config"
  printf '[/Script/AndroidRuntimeSettings.AndroidRuntimeSettings]\nPackageName=com.immutable.audienceprobe\n' > "$HOST/Config/DefaultEngine.ini"
  if [[ $kind != none ]]; then
    rmdir "$HOST/Plugins"
    copy_plugin_into "$HOST"
  fi
  [[ $kind != attribution ]] || set_attribution "$HOST/Config/DefaultGame.ini" True
}

# copy_plugin_into <project dir>: the plugin as a studio's project holds it, without this checkout's build output.
copy_plugin_into() {
  tar -C "$REPO" --exclude=Binaries --exclude=Intermediate -cf - Plugins | tar -C "$1" -xf -
}

# Puts the sample's ini files back and removes what the package steps generated in it, the signing key included.
android_restore() {
  cp "$OUT/DefaultGame.ini.orig" "$APP/Config/DefaultGame.ini" 2> /dev/null || true
  cp "$OUT/DefaultEngine.ini.orig" "$APP/Config/DefaultEngine.ini" 2> /dev/null || true
  rm -rf "$APP/Plugins" "$APP/Build"
  stop_watched
}

android() {
  [[ $PLATFORM == Mac ]] || { echo "android runs on Mac only" >&2; return 2; }
  local sizes=() limit=${ANDROID_PLUGIN_SIZE_LIMIT_MB:-}
  [[ $limit =~ ^[0-9]+$ ]] || { echo "::error::ANDROID_PLUGIN_SIZE_LIMIT_MB must be a whole number of MB, not '${limit}'"; return 1; }

  clean_outputs
  # Both are made here and deleted on exit. Outside CI they may be someone's own, so stop instead of deleting them.
  if [[ -n ${GITHUB_ACTIONS:-} ]]; then
    rm -rf "$APP/Plugins" "$APP/Build"
  elif [[ -e $APP/Plugins || -e $APP/Build ]]; then
    echo "::error::$APP/Plugins or $APP/Build already exists. This mode makes both and deletes them when it ends, so move them first."
    return 1
  fi
  android_sdk
  # A copy, never a link: a link into the checkout broke the editor's link step on Mac.
  copy_plugin_into "$APP"
  cp "$APP/Config/DefaultGame.ini" "$OUT/DefaultGame.ini.orig"
  cp "$APP/Config/DefaultEngine.ini" "$OUT/DefaultEngine.ini.orig"
  trap android_restore EXIT
  trap 'exit 143' INT TERM
  sweep

  # The sample is the thing under test: both packages run the UPL, the Java and Gradle.
  android_package "$APP" AudienceSample sample-off
  android_check "$APK" off "$APP"
  result "android sample, attribution off: packaged, no AD_ID permission, AudienceAdIdFiles kept, AudienceAttribution left out"
  set_attribution "$APP/Config/DefaultGame.ini" True
  android_package "$APP" AudienceSample sample-on
  android_check "$APK" on "$APP"
  result "android sample, attribution on: packaged, AD_ID permission, both Java classes kept, both Play dependencies"
  rm -rf "$OUT"/android-sample-*

  # The sample cannot be built without the plugin, so the size is read from an empty game.
  local kind
  for kind in none plugin attribution; do
    android_probe "probe-$kind" "$kind"
    android_package "$HOST" ImmutableSample "probe-$kind"
    sizes+=("$(stat -f %z "$APK")")
    rm -rf "$OUT/android-probe-$kind"
  done
  local status=0
  echo "::group::Size check (limit ${limit} MB)"
  "$REPO/.github/scripts/android-size-check.sh" "$limit" "${sizes[@]}" 2>&1 | tee "$OUT/android-size.txt" || status=$?
  echo "::endgroup::"
  sed 's/^/RESULT android size: /' "$OUT/android-size.txt" >> "$OUT/results.txt"
  return "$status"
}

case "$MODE" in
  audience) audience ;;
  layouts)
    [[ $PLATFORM == Linux ]] || { echo "layouts runs on Linux only" >&2; exit 2; }
    layouts ;;
  zip) zip_test ;;
  sample) sample ;;
  e2e) e2e ;;
  android) android ;;
  check) check ;;
  cleanup) sweep ;;
  *) echo "unknown mode: $MODE" >&2; exit 2 ;;
esac
