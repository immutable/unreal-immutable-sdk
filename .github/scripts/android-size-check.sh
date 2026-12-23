#!/usr/bin/env bash
# Compares the size of the same game packaged for Android without the Audience plugin, with it, and with it and mobile
# attribution on. Prints the three sizes and the two differences, and fails when a difference is above the limit.
#   android-size-check.sh <limit MB> <bytes without plugin> <bytes with plugin> <bytes with attribution>
# A difference of zero or less fails too: the plugin was then most likely not packaged at all.
set -euo pipefail

usage() { echo "usage: android-size-check.sh <limit MB> <bytes without plugin> <bytes with plugin> <bytes with attribution>" >&2; exit 2; }
(( $# == 4 )) || usage
for n in "$@"; do [[ $n =~ ^[0-9]+$ ]] || usage; done

limit_mb=$1 base=$2 plugin=$3 attribution=$4
mb() { awk -v b="$1" 'BEGIN { printf "%.2f", b / 1048576 }'; }
limit=$(( limit_mb * 1048576 ))

echo "Without the plugin:      $(mb "$base") MB ($base bytes)"
echo "With the plugin:         $(mb "$plugin") MB ($plugin bytes)"
echo "With mobile attribution: $(mb "$attribution") MB ($attribution bytes)"

status=0
check() {
  local label=$1 delta=$(( $2 - base ))
  local verdict=ok
  if (( delta <= 0 )); then
    verdict="FAIL, not larger than the build without the plugin: was it packaged?"
    status=1
  elif (( delta > limit )); then
    verdict="FAIL, above the limit of $limit_mb MB"
    status=1
  fi
  echo "Added by $label: $(mb "$delta") MB ($delta bytes): $verdict"
}
check "the plugin" "$plugin"
check "the plugin with mobile attribution" "$attribution"
exit "$status"
