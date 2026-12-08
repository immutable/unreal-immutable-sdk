#!/usr/bin/env bash
# Builds ImmutableAudience-<version>.zip from Plugins/ImmutableAudience, then checks its layout.
#   package-audience.sh [outdir]      outdir defaults to dist
# The version comes from VersionName in ImmutableAudience.uplugin. With GITHUB_OUTPUT set, version, beta and zip are
# written there for the release workflow.
set -euo pipefail

cd "$(dirname "$0")/../.."
name=ImmutableAudience
uplugin=Plugins/$name/$name.uplugin
out=${1:-dist}

fail() { echo "package-audience: $*" >&2; exit 1; }

version=$(jq -r '.VersionName' "$uplugin")
beta=$(jq -r '.IsBetaVersion // false' "$uplugin")
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || fail "VersionName '$version' is not X.Y.Z"
mkdir -p "$out"
zip=$(cd "$out" && pwd)/$name-$version.zip
rm -f "$zip"

# Tracked files only, so a local Binaries or Intermediate folder can never get in.
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/tree/$name"
git ls-files -z "Plugins/$name" |
  while IFS= read -r -d '' f; do
    [[ -L $f ]] && fail "$f is a symlink; the zip would copy what it points to"
    rel=${f#"Plugins/"}
    mkdir -p "$stage/tree/$(dirname "$rel")"
    cp -p "$f" "$stage/tree/$rel"
  done
cp LICENSE "$stage/tree/$name/LICENSE"
find "$stage/tree" -exec touch -t 202001010000 {} +  # same input, same zip
(cd "$stage/tree" && find "$name" -type f | LC_ALL=C sort | zip -X -q "$zip" -@)

echo "::group::unzip -l"
unzip -l "$zip"
echo "::endgroup::"

entries=$(unzip -Z1 "$zip")
[[ $(printf '%s\n' "$entries" | cut -d/ -f1 | sort -u) == "$name" ]] || fail "the zip must have one top folder, $name/"
if grep -Eq '(^|/)(Binaries|Intermediate|Saved|DerivedDataCache)(/|$)' <<<"$entries"; then
  fail "the zip holds a Binaries, Intermediate, Saved or DerivedDataCache folder"
fi
for required in "$name/$name.uplugin" "$name/LICENSE" "$name/README.md"; do
  grep -qxF "$required" <<<"$entries" || fail "missing $required"
done
grep -q 'Apache License' <<<"$(unzip -p "$zip" "$name/LICENSE")" || fail "LICENSE is not Apache 2.0"
[[ $(unzip -p "$zip" "$name/$name.uplugin" | jq -r '.VersionName') == "$version" ]] || fail "uplugin version differs"

# Unzipping into a project's Plugins folder must give Plugins/ImmutableAudience.
check=$stage/project
mkdir -p "$check/Plugins"
unzip -q "$zip" -d "$check/Plugins"
[[ -f $check/Plugins/$name/$name.uplugin ]] || fail "Plugins/$name/$name.uplugin missing after unzip"

echo "$zip"
if [[ -n ${GITHUB_OUTPUT:-} ]]; then
  { echo "version=$version"; echo "beta=$beta"; echo "zip=$zip"; } >> "$GITHUB_OUTPUT"
fi
