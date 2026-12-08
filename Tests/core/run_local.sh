#!/bin/sh
# Builds and runs the core tests with the system C++ compiler. No CMake needed.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
core="$here/../../Plugins/ImmutableAudience/Source/ImmutableAudience/ImmutableAudienceCore"
out=${TMPDIR:-/tmp}/imtbl_core_tests
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -fno-exceptions -I"$core/Public" \
  -DFIXTURES_DIR="\"$here/../fixtures\"" "$core"/Private/*.cpp "$here"/*.cpp -o "$out"
"$out"
