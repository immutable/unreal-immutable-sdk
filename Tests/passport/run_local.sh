#!/bin/sh
# Builds and runs the Passport core tests with the system C++ compiler. No CMake needed.
# EXTRA_FLAGS is deliberately word-split (e.g. "-fsanitize=address,undefined").
# shellcheck disable=SC2086
set -eu
here=$(cd "$(dirname "$0")" && pwd)
auth="$here/../../Plugins/ImmutableAuth/Source/ImmutableAuthCore"
wallet="$here/../../Plugins/ImmutableWallet/Source/ImmutableWalletCore"
common="$here/../../Plugins/ImmutableCommon/Source/ImmutableCommon"
out=${TMPDIR:-/tmp}/imtbl_passport_tests
for f in "$auth"/Private/*.cpp "$wallet"/Private/*.cpp "$common"/Private/Value.cpp; do
  set -- "$@" "$f"
done
xk="$wallet/ThirdParty/xkcp"
${CC:-cc} -std=c99 -O2 -I"$xk" -c "$xk/KeccakP-1600-inplace32BI.c" -o "$out.k1.o" ${EXTRA_FLAGS:-}
${CC:-cc} -std=c99 -O2 -I"$xk" -c "$xk/KeccakSpongeWidth1600.c" -o "$out.k2.o" ${EXTRA_FLAGS:-}
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -fno-exceptions -DGOLDEN_JSON_PATH="\"$here/golden/golden.json\"" -I"$auth/Public" -I"$wallet/Public" -I"$common/Public" -I"$xk" "$out.k1.o" "$out.k2.o" \
  "$@" "$here"/*.cpp -o "$out" ${EXTRA_FLAGS:-}
"$out"
