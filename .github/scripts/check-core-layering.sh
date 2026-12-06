#!/bin/sh
# Guards the layering the tests depend on, for every engine-free core:
#   1. The core stays engine-free (no Unreal headers, no UE macros).
#   2. Public headers live under Public/<CoreName>/ so names cannot collide
#      with engine or third-party headers.
#   3. Every JSON file (fixtures, .uplugin) parses.
set -eu
cd "$(dirname "$0")/../.."
fail=0

for pair in ImmutableAudience:ImmutableAudienceCore ImmutableAuth:ImmutableAuthCore ImmutableWallet:ImmutableWalletCore ImmutableCommon:ImmutableCommon; do
  plugin=${pair%%:*}; name=${pair##*:}
  core=$(find "Plugins/$plugin/Source" -type d -name "$name" | head -n 1)
  [ -n "$core" ] || { echo "core folder $name not found"; fail=1; continue; }

  # The module stub is the one file allowed to include Unreal headers.
  bad=$(grep -rnE '#include +"(CoreMinimal|CoreUObject|Engine|HAL/|Misc/|Containers/|UObject/|Modules/)|UCLASS|UPROPERTY|UE_LOG|FString|TArray' \
    "$core/Public" "$core/Private" --include='*.h' --include='*.cpp' \
    | grep -v "${name}Module.cpp" || true)
  if [ -n "$bad" ]; then
    echo "Unreal dependency inside the engine-free core $name:"; echo "$bad"; fail=1
  fi

  stray=$(find "$core/Public" -maxdepth 1 -type f -name '*.h' || true)
  if [ -n "$stray" ]; then
    echo "Public headers must live in Public/$name/:"; echo "$stray"; fail=1
  fi
done

for f in Tests/fixtures/*.json Plugins/*/*.uplugin; do
  python3 -c 'import json,sys; json.load(open(sys.argv[1]))' "$f" || { echo "invalid JSON: $f"; fail=1; }
done

exit $fail
