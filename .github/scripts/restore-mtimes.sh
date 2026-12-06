#!/usr/bin/env bash
# After restoring cached build outputs. A fresh checkout stamps every source file "now", which is newer than every cached
# object, so UnrealBuildTool would rebuild everything. Give all tracked files an old time, then give only the files
# that differ from the commit the cache was built at the current time. .ci-cache/sha holds that commit.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
sha=$(cat .ci-cache/sha 2>/dev/null || true)
if [ -z "$sha" ] || ! git cat-file -e "$sha^{commit}" 2>/dev/null; then echo "no usable cache commit: full build"; exit 0; fi
git ls-files -z | xargs -0 touch -d '2000-01-01 00:00:00'
changed=$(git diff --name-only --diff-filter=ACMR "$sha" HEAD)
[ -z "$changed" ] || printf '%s\n' "$changed" | xargs -d '\n' touch
echo "cache from $sha; $(printf '%s' "$changed" | grep -c . || true) files changed since"
