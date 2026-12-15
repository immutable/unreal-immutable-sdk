#!/usr/bin/env bash
# Tests release-logic.sh against a temporary git repository, plus a few checks on how the workflows are wired.
# It needs no network and no token, so it is safe to run anywhere:  .github/scripts/test-release-logic.sh
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
logic=$root/.github/scripts/release-logic.sh
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

failures=0
checks=0

expect() { # expect <name> <expected> <actual>
  checks=$((checks + 1))
  if [[ $2 == "$3" ]]; then
    echo "ok    $1"
  else
    echo "FAIL  $1: expected '$2', got '$3'" >&2
    failures=$((failures + 1))
  fi
}

expect_fail() { # expect_fail <name> <command...>
  local name=$1
  shift
  checks=$((checks + 1))
  if "$@" >/dev/null 2>&1; then
    echo "FAIL  $name: the command succeeded" >&2
    failures=$((failures + 1))
  else
    echo "ok    $name"
  fi
}

expect_ok() { # expect_ok <name> <command...>
  local name=$1
  shift
  checks=$((checks + 1))
  if "$@" >/dev/null 2>&1; then
    echo "ok    $name"
  else
    echo "FAIL  $name: the command failed" >&2
    failures=$((failures + 1))
  fi
}

# A repository whose tag dates disagree with version order, so a date based choice would be wrong.
repo=$work/repo
mkdir "$repo"
git -C "$repo" init -q
export GIT_AUTHOR_NAME=test GIT_AUTHOR_EMAIL=test@example.com GIT_COMMITTER_NAME=test GIT_COMMITTER_EMAIL=test@example.com
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null
git -C "$repo" commit -q --allow-empty -m "root"
root_sha=$(git -C "$repo" rev-parse HEAD)
for tag in v1.11.4 v1.11.5 audience/v0.1.0 audience/v0.2.0 0.1.0 v0.3.0.alpha v1.2.10 audience/v0.10.0 v1.0.0-rc1 audience/v0.2.0.alpha; do
  git -C "$repo" commit -q --allow-empty -m "for $tag"
  git -C "$repo" tag "$tag"
done
tags=$(git -C "$repo" tag --list)

prev() { printf '%s\n' "$tags" | "$logic" previous-tag "$@"; }
start() { (cd "$repo" && printf '%s\n' "$tags" | "$logic" range-start "$@"); }

echo "previous tag, passport series"
expect "v1.11.5 follows v1.11.4" v1.11.4 "$(prev passport v1.11.5)"
expect "an unreleased v1.12.0 follows v1.11.5, not an audience tag" v1.11.5 "$(prev passport v1.12.0)"
expect "v1.11.4 follows v1.2.10, the numeric order, not the date order" v1.2.10 "$(prev passport v1.11.4)"
expect "the lowest passport tag has no previous (alpha, rc and bare tags are ignored)" "" "$(prev passport v1.0.0)"
expect "a release candidate tag is ignored" "" "$(prev passport v1.0.1)"
expect "a repeated tag name changes nothing" v1.11.4 "$(printf '%s\n%s\n' "$tags" v1.11.5 | "$logic" previous-tag passport v1.11.5)"

echo "previous tag, audience series"
expect "audience/v0.2.0 follows audience/v0.1.0" audience/v0.1.0 "$(prev audience audience/v0.2.0)"
expect "audience/v0.10.0 is above audience/v0.2.0" audience/v0.2.0 "$(prev audience audience/v0.10.0)"
expect "audience/v0.11.0 follows audience/v0.10.0, not a v1 tag" audience/v0.10.0 "$(prev audience audience/v0.11.0)"
expect "the first audience release has no previous tag" "" "$(prev audience audience/v0.1.0)"
expect "an alpha audience tag is ignored" audience/v0.2.0 "$(prev audience audience/v0.3.0)"

echo "range start"
expect "a later audience release starts at the previous audience tag" audience/v0.10.0 "$(start audience audience/v0.11.0)"
expect "the first audience release starts at the root commit" "$root_sha" "$(start audience audience/v0.1.0)"
expect "a later passport release starts at the previous passport tag" v1.11.5 "$(start passport v1.12.0)"
expect "the first passport release starts at the root commit" "$root_sha" "$(start passport v1.0.0)"

lsremote=$(printf 'aaa111\trefs/tags/v1.11.4\nbbb222\trefs/tags/v1.11.5\nccc333\trefs/tags/audience/v0.1.0\nddd444\trefs/tags/audience/v0.2.0\n')
expect "git ls-remote lines work as input" v1.11.4 "$(printf '%s\n' "$lsremote" | "$logic" previous-tag passport v1.11.5)"
expect "git ls-remote lines work for the audience series" audience/v0.1.0 "$(printf '%s\n' "$lsremote" | "$logic" previous-tag audience audience/v0.2.0)"

echo "wrong series or malformed current tag"
expect_fail "a v1 tag is not an audience tag" prev audience v1.11.5
expect_fail "an audience tag is not a passport tag" prev passport audience/v0.2.0
expect_fail "a bare version is not a tag" prev passport 1.2.3
expect_fail "an unknown series" prev both v1.0.0
expect_fail "an alpha tag is not a release tag" prev passport v1.12.0.alpha

echo "series from labels"
series() { printf '%s\n' "$@" | "$logic" series; }
expect "audience-release is audience" audience "$(series bug audience-release)"
expect "release is passport" passport "$(series release chore)"
expect "audience-feature alone is none" none "$(series audience-feature feature)"
expect "similar names are not release labels" none "$(series prerelease audience-release-notes releases)"
expect "label case is ignored, as contains() does" audience "$(series Audience-Release)"
expect "no labels is none" none "$("$logic" series </dev/null)"
expect_fail "both release labels is refused" series release audience-release

echo "labels for a merged pull request"
fixtures=$root/.github/scripts/fixtures
labels() { local branch=$1; shift; printf '%s\n' "$@" | "$logic" audience-labels "$branch" | tr '\n' ' ' | sed 's/ $//'; }
expect "only Audience files: the kind and audience-only" "audience-feature audience-only" "$(labels feat/x Plugins/ImmutableAudience/Source/A.cpp)"
expect "Audience with .github, the root README, Tests and Samples is still only Audience" "audience-fix audience-only" "$(labels fix/x Plugins/ImmutableAudience/A.h .github/workflows/a.yml README.md Tests/core/a.cpp Samples/S/s.cpp .gitignore CODEOWNERS CPPLINT.cfg LICENSE)"
expect "Audience and a v1 source file: the kind only, so Passport notes keep it" "audience-chore" "$(labels chore/x Plugins/ImmutableAudience/A.h Source/Immutable/B.cpp)"
expect "Audience and Immutable.uplugin counts as both" "audience-performance" "$(labels perf/x Plugins/ImmutableAudience/A.h Immutable.uplugin)"
expect "Audience and Web counts as both" "audience-docs" "$(labels docs/x Web/index.js Plugins/ImmutableAudience/A.h)"
expect "Audience and a root folder nobody listed counts as both" "audience-chore" "$(labels other/x Plugins/ImmutableAudience/A.h NewFolder/f.txt)"
expect "a v1 only pull request gets nothing" "" "$(labels feat/x Source/Immutable/B.cpp Content/c.uasset Resources/r.png)"
expect "a pull request with neither plugin gets nothing" "" "$(labels feat/x .github/workflows/a.yml README.md Tests/core/a.cpp)"
expect "no files gets nothing" "" "$(labels feat/x </dev/null)"
expect "a folder that only starts like the Audience folder is not Audience" "" "$(labels feat/x Plugins/ImmutableAudienceTools/a.cpp)"
expect "a file moved out of the Audience folder counts as Audience" "audience-chore audience-only" "$(labels chore/x Plugins/ImmutableCommon/V.cpp Plugins/ImmutableAudience/V.cpp)"
expect "a file moved out of v1 into Audience counts as both" "audience-chore" "$(labels chore/x Plugins/ImmutableAudience/V.cpp Source/Immutable/V.cpp)"
for pair in feat/a:feature fix/a:fix perf/a:performance docs/a:docs chore/a:chore refactor/a:chore main:chore; do
  expect "branch ${pair%%:*} gives audience-${pair##*:}" "audience-${pair##*:} audience-only" "$(labels "${pair%%:*}" Plugins/ImmutableAudience/A.h)"
done
titled() { local branch=$1 title=$2; shift 2; printf '%s\n' "$@" | "$logic" audience-labels "$branch" "$title" | tr '\n' ' ' | sed 's/ $//'; }
audience_file=Plugins/ImmutableAudience/A.h
expect "a fix title on a feat branch is a fix" "audience-fix audience-only" "$(titled feat/x 'fix: stop the crash' $audience_file)"
expect "a ticket id before the prefix is skipped" "audience-fix audience-only" "$(titled feat/x 'RUNE-123: fix: stop the crash' $audience_file)"
expect "several ticket ids before the prefix are skipped" "audience-performance audience-only" "$(titled feat/x 'RUNE-1, RUNE-2: perf(core): faster flush' $audience_file)"
expect "a breaking prefix still counts" "audience-feature audience-only" "$(titled fix/x 'feat!: new call' $audience_file)"
expect "a docs title is docs" "audience-docs audience-only" "$(titled feat/x 'docs: explain consent' $audience_file)"
for prefix in ci build test refactor style; do
  expect "a $prefix title is left out of the notes" "ignore audience-only" "$(titled feat/x "RUNE-9: $prefix: tidy" $audience_file)"
done
expect "a ci title that also changes a v1 file stays in Passport notes" "audience-chore" "$(titled feat/x 'ci: tidy' $audience_file Source/Immutable/B.cpp)"
expect "a breaking ci or refactor title is never ignored" "audience-chore audience-only" "$(titled feat/x 'refactor(api)!: rename SetConsent' $audience_file)"
expect "a scope and a breaking mark still count" "audience-feature audience-only" "$(titled fix/x 'feat(core)!: new call' $audience_file)"
expect "an uppercase prefix follows the branch" "audience-fix audience-only" "$(titled fix/x 'Fix: x' $audience_file)"
expect "a prefix with no space after the colon follows the branch" "audience-fix audience-only" "$(titled fix/x 'fix:x' $audience_file)"
expect_fail "audience-labels takes at most a branch and a title" "$logic" audience-labels feat/x a b
expect "a title without a prefix follows the branch" "audience-feature audience-only" "$(titled feat/x 'RUNE-578: Make it safer' $audience_file)"
expect "an unknown prefix follows the branch" "audience-fix audience-only" "$(titled fix/x 'wip: later' $audience_file)"
expect "a prefix in the middle of a title is not a prefix" "audience-feature audience-only" "$(titled feat/x 'Make it safer, fix: later' $audience_file)"
expect "a title changes nothing when no Audience file changed" "" "$(titled feat/x 'fix: x' Source/Immutable/B.cpp)"
expect "real list: the new plugin pull request (Audience and the shared plugin)" "audience-feature audience-only" "$("$logic" audience-labels feat/unreal-audience-plugin <"$fixtures/new-plugin.paths" | tr '\n' ' ' | sed 's/ $//')"
expect "real list: Audience with CI, samples and tests" "audience-feature audience-only" "$("$logic" audience-labels feat/audience-fold-ci-release <"$fixtures/audience-ci-tests-samples.paths" | tr '\n' ' ' | sed 's/ $//')"
expect "real list: the release workflows pull request touches no Audience file" "" "$("$logic" audience-labels feat/release-per-plugin <"$fixtures/release-workflows.paths")"
filter=$(sed -n "s/.*--jq '\([^']*\)'.*/\1/p" "$root/.github/workflows/label-pr.yml")
expect "a file renamed out of the Audience folder is found by the labeler's own jq filter" "audience-chore audience-only" "$(jq -r "$filter" "$fixtures/pulls-files.json" | "$logic" audience-labels chore/x | tr '\n' ' ' | sed 's/ $//')"
prefixes=0
while IFS=': ' read -r kind prefix; do
  prefix=${prefix//[\'*]/}
  expect "branch ${prefix}x follows .github/pr-labeler/config.yml: audience-$kind" "audience-$kind" "$(labels "${prefix}x" Plugins/ImmutableAudience/A.h | cut -d' ' -f1)"
  prefixes=$((prefixes + 1))
done < <(grep -E "^[a-z]+: '?[a-z]+/\*'?$" "$root/.github/pr-labeler/config.yml")
expect "every prefix in config.yml was checked" 5 "$prefixes"

echo "team check"
mkdir "$work/bin"
cat >"$work/bin/gh" <<'STUB'
#!/usr/bin/env bash
# Stands in for: gh api ... --jq <filter> /orgs/immutable/teams/<team>/memberships/<login>. FAKE_STATES lists team=state words.
path=${*: -1}
filter=""
previous=""
for arg in "$@"; do
  [[ $previous == --jq ]] && filter=$arg
  previous=$arg
done
echo "$path" >>"$FAKE_CALLS"
if [[ ${FAKE_FAIL:-} == 1 ]]; then
  echo active
  echo "gh: HTTP 500" >&2
  exit 1
fi
team=${path#/orgs/immutable/teams/}
team=${team%%/*}
for entry in $FAKE_STATES; do
  if [[ ${entry%%=*} == "$team" ]]; then
    json=$(printf '{"url":"https://api.github.com%s","role":"member","state":"%s"}' "$path" "${entry#*=}")
    if [[ -n $filter ]]; then jq -r "$filter" <<<"$json"; else echo "$json"; fi
    exit 0
  fi
done
echo '{"message":"Not Found","status":"404"}'
echo "gh: Not Found (HTTP 404)" >&2
exit 1
STUB
chmod +x "$work/bin/gh"
member() { # member <login> "<team=state ...>" [fail]
  : >"$work/calls"
  : >"$work/env"
  PATH="$work/bin:$PATH" GITHUB_ENV="$work/env" FAKE_CALLS="$work/calls" FAKE_STATES="$2" FAKE_FAIL="${3:-}" \
    "$root/.github/scripts/check_team_membership.sh" "$1" >/dev/null 2>&1 || true
  grep '^IS_MEMBER=' "$work/env" | tail -n 1
}
calls() { tr '\n' ' ' <"$work/calls" | sed 's/ $//'; }
teams_url="/orgs/immutable/teams"
expect "the passport team alone is not enough" IS_MEMBER=false "$(member alice "passport=active")"
expect "an active member of the SDK integrations team" IS_MEMBER=true "$(member alice "ped-stream-sdk-integrations-list=active")"
expect "an active member of the blockchain team" IS_MEMBER=true "$(member alice "ped-engineering-blockchain-list=active")"
expect "a login in no team is not a member" IS_MEMBER=false "$(member alice "")"
expect "both teams were asked about that login" "$teams_url/ped-stream-sdk-integrations-list/memberships/alice $teams_url/ped-engineering-blockchain-list/memberships/alice" "$(member alice "" >/dev/null; calls)"
expect "a pending invitation is not a member" IS_MEMBER=false "$(member alice "ped-stream-sdk-integrations-list=pending ped-engineering-blockchain-list=pending")"
expect "an API error fails closed, even when it printed active" IS_MEMBER=false "$(member alice "ped-stream-sdk-integrations-list=active" 1)"
expect "an empty login fails closed and asks nobody" IS_MEMBER=false "$(member "" "ped-stream-sdk-integrations-list=active")"
expect "no team was asked for the empty login" "" "$(member "" "ped-stream-sdk-integrations-list=active" >/dev/null; calls)"
expect "a login with a slash fails closed and asks nobody" IS_MEMBER=false "$(member "a/../b" "ped-stream-sdk-integrations-list=active")"
expect "the first team that says active stops the search" "$teams_url/ped-stream-sdk-integrations-list/memberships/alice" "$(member alice "ped-stream-sdk-integrations-list=active ped-engineering-blockchain-list=active" >/dev/null; calls)"

echo "first release"
has() { printf '%s\n' "$3" | "$logic" has-tag "$1" "$2"; }
expect_fail "no tag at all: the version was never released" has audience audience/v0.1.0 ""
expect_fail "v1 tags do not release an audience version" has audience audience/v0.1.0 $'v1.11.5\n0.1.0'
expect_fail "another audience tag does not release this version" has audience audience/v0.1.0 $'v1.11.5\naudience/v0.2.0'
expect_fail "an alpha tag of the version does not count" has audience audience/v0.1.0 $'audience/v0.1.0.alpha'
expect_fail "a tag that only starts like the version does not count" has audience audience/v0.1.0 $'audience/v0.1.01\naudience/v0.1.0.1'
expect_ok "the tag of the version means later releases are bumps" has audience audience/v0.1.0 $'v1.11.5\naudience/v0.1.0'
expect_ok "git ls-remote lines with the tag count" has audience audience/v0.1.0 "$lsremote"
expect_fail "git ls-remote lines without the tag do not count" has audience audience/v0.3.0 "$lsremote"
expect_fail "a v1 tag is not an audience tag" has audience v1.11.5 "$lsremote"
expect_fail "an audience tag is not a v1 tag" has passport audience/v0.1.0 "$lsremote"
expect_ok "a v1 tag counts in the passport series" has passport v1.11.5 "$lsremote"
expect_fail "an unknown series" has both v1.0.0 "v1.0.0"

echo "version bump"
expect "patch" 0.1.1 "$("$logic" bump 0.1.0 patch)"
expect "patch rolls over ten" 0.1.10 "$("$logic" bump 0.1.9 patch)"
expect "minor resets the patch" 0.2.0 "$("$logic" bump 0.1.7 minor)"
expect "minor rolls over ten" 1.10.0 "$("$logic" bump 1.9.9 minor)"
expect "leading zeros are not read as octal" 1.8.10 "$("$logic" bump 1.08.09 patch)"
expect_fail "major is not offered" "$logic" bump 1.2.3 major
expect_fail "an alpha version is refused" "$logic" bump 1.2.3.alpha patch
expect_fail "a short version is refused" "$logic" bump 1.2 patch

echo "version file"
uplugin=$work/ImmutableAudience.uplugin
cp "$root/Plugins/ImmutableAudience/ImmutableAudience.uplugin" "$uplugin"
current=$(jq -r .VersionName "$uplugin")
"$logic" set-uplugin-version "$uplugin" "$current"
expect "setting the same version leaves the file byte for byte the same" "" "$(diff "$root/Plugins/ImmutableAudience/ImmutableAudience.uplugin" "$uplugin" || true)"
next=$("$logic" bump "$current" patch)
"$logic" set-uplugin-version "$uplugin" "$next"
expect "VersionName holds the new version" "$next" "$(jq -r .VersionName "$uplugin")"
changed=$(diff "$root/Plugins/ImmutableAudience/ImmutableAudience.uplugin" "$uplugin" | grep -c '^>' || true)
expect "only one line of the file changes" 1 "$changed"
expect_fail "a bad version is refused" "$logic" set-uplugin-version "$uplugin" 1.2

echo "release notes"
body=$(printf '## Features\nAdd the thing\n' | "$logic" notes 0.2.0)
tick='`'
expect "notes start with the install line" "Install from the attached ${tick}ImmutableAudience-0.2.0.zip${tick}, not from Source code (zip). Steps are in the plugin README." "$(head -n 1 <<<"$body")"
expect "notes keep the changelog" "Add the thing" "$(grep -F "Add the" <<<"$body")"
cased=$(printf '## Features\n\n- add the thing (#1)\n- Already capital (#2)\n- 3D fix (#3)\n- %scode%s first (#4)\n-no space (#5)\n\n## fixes\n\n- stop x: y (#6)\n' "$tick" "$tick" | "$logic" notes 0.2.0 | tail -n +3)
expect "a lower case bullet starts with a capital, and its suffix is kept" "- Add the thing (#1)" "$(grep -F 'the thing' <<<"$cased")"
expect "a bullet that starts with a capital is unchanged" "- Already capital (#2)" "$(grep -F 'Already' <<<"$cased")"
expect "a bullet that starts with a digit is unchanged" "- 3D fix (#3)" "$(grep -F '3D' <<<"$cased")"
expect "a bullet that starts with a backtick is unchanged" "- ${tick}code${tick} first (#4)" "$(grep -F 'first' <<<"$cased")"
expect "a line with no bullet space is unchanged" "-no space (#5)" "$(grep -F 'no space' <<<"$cased")"
expect "headings are unchanged, lower case or not" "## Features ## fixes" "$(grep '^#' <<<"$cased" | tr '\n' ' ' | sed 's/ $//')"
expect "only the first letter of a bullet changes" "- Stop x: y (#6)" "$(grep -F 'Stop' <<<"$cased")"
expect "an empty changelog says so" "No pull requests with an audience-* label in this range." "$("$logic" notes 0.2.0 </dev/null | tail -n 1)"

echo "workflow wiring"
workflows=$root/.github/workflows
expect "only tag.yml is named Tag Release" "$workflows/tag.yml" "$(grep -lE '^name: "?Tag Release"?[[:space:]]*$' "$workflows"/*.yml | tr '\n' ' ' | sed 's/ $//')"
expect "no workflow uses pull_request_target" "" "$(grep -l 'pull_request_target' "$workflows"/*.yml || true)"
expect "tag.yml starts only on the exact release label" "1" "$(grep -c "contains(github.event.pull_request.labels.\*.name, 'release')" "$workflows/tag.yml")"
expect "tag.yml does not mention audience" "" "$(grep -i audience "$workflows/tag.yml" || true)"
passport_ignore=$(grep '"ignore_labels"' "$workflows/release.yml" || true)
audience_ignore=$(grep '"ignore_labels"' "$workflows/audience-release.yml" || true)
kinds=$(for branch in feat/a fix/a perf/a docs/a chore/a; do printf 'Plugins/ImmutableAudience/A.h\n' | "$logic" audience-labels "$branch" | head -n 1; done)
missing=""
while IFS= read -r kind; do
  grep -q "\"labels\": \\[\"$kind\"\\]" "$workflows/audience-release.yml" || missing="$missing $kind(not an Audience notes category)"
  [[ $passport_ignore != *"\"$kind\""* ]] || missing="$missing $kind(ignored by v1 notes, so a pull request that changes both would be lost)"
  [[ $audience_ignore != *"\"$kind\""* ]] || missing="$missing $kind(ignored by Audience notes)"
done <<<"$kinds"
[[ $passport_ignore == *'"audience-only"'* ]] || missing="$missing audience-only(not ignored by v1 notes)"
[[ $audience_ignore != *'"audience-only"'* ]] || missing="$missing audience-only(ignored by Audience notes)"
for file_line in "$passport_ignore" "$audience_ignore"; do
  [[ $file_line == *'"audience-release"'* ]] || missing="$missing audience-release(ignore_labels)"
done
expect "v1 notes skip audience-only and the version pull request, Audience notes group every kind and skip only the version pull request" "" "${missing# }"
expect "the labeler passes the title, and Audience notes skip the ignore label it can add" "1 yes" "$(grep -cF "audience-labels \"\$BRANCH\" \"\$TITLE\"" "$workflows/label-pr.yml") $([[ $audience_ignore == *'"ignore"'* ]] && echo yes || echo no)"
expect "the labeler gets its labels from release-logic.sh" 1 "$(grep -c 'release-logic.sh audience-labels' "$workflows/label-pr.yml")"
expect "Update SDK version stops an Audience version that was never released from being bumped" 1 "$(grep -cF "release-logic.sh has-tag audience \"audience/v\$CURRENT\"" "$workflows/update-version.yml")"
expect "Update SDK version checks the team for both packages" 2 "$(grep -c 'check_team_membership.sh' "$workflows/update-version.yml")"
expect "a real Audience release checks the team before it builds" 1 "$(grep -c 'check_team_membership.sh' "$workflows/audience-release.yml")"
expect "the team check runs only for a real manual run" 1 "$(grep -cF "if: \${{ github.event_name == 'workflow_dispatch' && inputs.dry_run == false }}" "$workflows/audience-release.yml")"
expect "the Passport team check names github.actor" 1 "$(grep -cF "check_team_membership.sh \"\${{ github.actor }}\"" "$workflows/update-version.yml")"
expect "both Audience team checks name github.actor too" "ACTOR: \${{ github.actor }}" "$(grep -h '^ *ACTOR:' "$workflows/update-version.yml" "$workflows/audience-release.yml" | sed 's/^ *//' | sort -u | tr '\n' ' ' | sed 's/ $//')"
team_line=$(grep -n 'check_team_membership.sh' "$workflows/audience-release.yml" | cut -d: -f1)
zip_line=$(grep -n 'package-audience.sh' "$workflows/audience-release.yml" | cut -d: -f1)
expect "the team check comes before the zip is built" yes "$([[ -n $team_line && -n $zip_line && $team_line -lt $zip_line ]] && echo yes || echo no)"

echo
echo "$checks checks, $failures failed"
[[ $failures -eq 0 ]]
