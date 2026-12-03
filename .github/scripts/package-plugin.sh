#!/bin/sh
# Builds a clean, reproducible source zip of one plugin: package-plugin.sh <PluginName> [outdir]
# Fab and the Unreal Marketplace build from source, so no Binaries/Intermediate/Saved. One plugin per zip.
set -eu
name=${1:?usage: package-plugin.sh <PluginName> [outdir]}
out=${2:-dist}
cd "$(dirname "$0")/../.."
src=Plugins/$name
[ -f "$src/$name.uplugin" ] || { echo "no such plugin: $src/$name.uplugin" >&2; exit 1; }

version=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["VersionName"])' "$src/$name.uplugin")
mkdir -p "$out"
zip_path=$(cd "$out" && pwd)/$name-$version.zip
rm -f "$zip_path"

# Stage a copy so timestamps can be fixed without touching the working tree.
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
(cd Plugins && find "$name" -type f \
   ! -path '*/Binaries/*' ! -path '*/Intermediate/*' ! -path '*/Saved/*' ! -path '*/DerivedDataCache/*' \
   ! -name '.DS_Store' | LC_ALL=C sort) > "$stage/files"
(cd Plugins && while IFS= read -r f; do mkdir -p "$stage/tree/$(dirname "$f")"; cp -p "$f" "$stage/tree/$f"; done < "$stage/files")
(cd "$stage/tree" && while IFS= read -r f; do TZ=UTC touch -t 202001010000 "$f"; done < "$stage/files")
# Sorted names, fixed times, no extra attributes: same input gives the same zip.
(cd "$stage/tree" && zip -X -q "$zip_path" -@ < "$stage/files")
echo "$zip_path"
unzip -l "$zip_path" | tail -1
