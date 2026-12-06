#pragma once

#include "CoreMinimal.h"
#include "ImmutableAudienceTypes.generated.h"

UENUM(BlueprintType)
enum class EImmutableConsentLevel : uint8
{
	None UMETA(ToolTip = "No tracking."),
	Anonymous UMETA(ToolTip = "Anonymous tracking: events carry an anonymous device id."),
	Full UMETA(ToolTip = "Full tracking: events may carry a known user id.")
};

UENUM(BlueprintType)
enum class EImmutableSkanCoarseValue : uint8
{
	None UMETA(ToolTip = "Send the fine value alone."),
	Low,
	Medium,
	High
};

UENUM(BlueprintType)
enum class EImmutableIdentityType : uint8
{
	Passport,
	Steam,
	Epic,
	Google,
	Apple,
	Discord,
	Email,
	Custom
};

UENUM(BlueprintType)
enum class EImmutableProgressionStatus : uint8
{
	Start,
	Complete,
	Fail
};

UENUM(BlueprintType)
enum class EImmutableResourceFlow : uint8
{
	Source,
	Sink
};

UENUM(BlueprintType)
enum class EImmutableAudienceErrorCode : uint8
{
	FlushFailed,
	ValidationRejected,
	ConsentSyncFailed,
	NetworkError,
	ConsentPersistFailed
};
