#!/bin/sh
# Builds and runs the Passport core tests with the system C++ compiler. No CMake needed.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
core="$here/../../Plugins/ImmutablePassport/Source/ImmutablePassportCore"
out=${TMPDIR:-/tmp}/imtbl_passport_tests
srcs=$(ls "$core"/Private/*.cpp | grep -v 'ImmutablePassportCoreModule\.cpp')
xk="$core/ThirdParty/xkcp"
${CC:-cc} -std=c99 -O2 -I"$xk" -c "$xk/KeccakP-1600-inplace32BI.c" -o "$out.k1.o" ${EXTRA_FLAGS:-}
${CC:-cc} -std=c99 -O2 -I"$xk" -c "$xk/KeccakSpongeWidth1600.c" -o "$out.k2.o" ${EXTRA_FLAGS:-}
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -fno-exceptions -DGOLDEN_JSON_PATH="\"$here/golden/golden.json\"" -I"$core/Public" -I"$xk" "$out.k1.o" "$out.k2.o" \
  $srcs "$here"/*.cpp -o "$out" ${EXTRA_FLAGS:-}
"$out"
