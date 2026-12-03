#!/bin/sh
# Builds and runs the core tests with the system C++ compiler. No CMake needed.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
core="$here/../../Plugins/ImmutableAudience/Source/ImmutableAudienceCore"
out=${TMPDIR:-/tmp}/imtbl_core_tests
srcs=$(ls "$core"/Private/*.cpp | grep -v 'ImmutableAudienceCoreModule\.cpp')
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -fno-exceptions -I"$core/Public" \
  -DFIXTURES_DIR="\"$here/../fixtures\"" $srcs "$here"/*.cpp -o "$out"
"$out"
