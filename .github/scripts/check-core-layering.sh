#!/usr/bin/env bash
# Guards what the core tests and the one-plugin layout depend on:
#   1. The engine-free core stays free of Unreal headers and macros.
#   2. Its public headers live under Public/ImmutableAudienceCore/, so names cannot collide with the engine's.
#   3. Nothing named ImmutableCommon or imtbl::common comes back.
#   4. The .uplugin and fixture files parse as JSON.
set -euo pipefail
cd "$(dirname "$0")/../.."
fail=0

core=Plugins/ImmutableAudience/Source/ImmutableAudience/ImmutableAudienceCore

bad=$(grep -rnE '#include +[<"](CoreMinimal|CoreUObject|Engine|HAL/|Misc/|Containers/|UObject/|Modules/)|UCLASS|UPROPERTY|UE_LOG|FString|TArray' \
  "$core/Public" "$core/Private" --include='*.h' --include='*.cpp' || true)
if [[ -n $bad ]]; then
  echo "Unreal dependency inside the engine-free core:"; echo "$bad"; fail=1
fi

stray=$(find "$core/Public" -maxdepth 1 -type f -name '*.h')
if [[ -n $stray ]]; then
  echo "Public headers must live in Public/ImmutableAudienceCore/:"; echo "$stray"; fail=1
fi

leftover=$(grep -rnE 'ImmutableCommon|imtbl::common|IMTBL_COMMON_API' Plugins || true)
extra=$(find Plugins -iname 'ImmutableCommon*')
if [[ -n $leftover || -n $extra ]]; then
  echo "Audience is one plugin, with no ImmutableCommon:"; echo "$leftover"; echo "$extra"; fail=1
fi

for f in Tests/fixtures/*.json Plugins/*/*.uplugin; do
  jq empty "$f" || { echo "invalid JSON: $f"; fail=1; }
done

exit "$fail"
