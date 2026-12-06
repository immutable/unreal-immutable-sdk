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
enum class EImmutablePushProvider : uint8
{
	Apns UMETA(DisplayName = "APNs (iOS)"),
	Fcm UMETA(DisplayName = "FCM (Android)")
};

/** Sends a SKAdNetwork conversion value when a tracked event matches. iOS only; fine value 0-63. */
USTRUCT(BlueprintType)
struct FImmutableSkanRule
{
	GENERATED_BODY()

	/** The tracked event that triggers the update, e.g. "tutorial_complete". */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audience")
	FString EventName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audience", meta = (ClampMin = "0", ClampMax = "63"))
	int32 FineValue = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audience")
	EImmutableSkanCoarseValue CoarseValue = EImmutableSkanCoarseValue::None;

	/** Needs a coarse value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audience")
	bool bLockWindow = false;

	/** Only fire when the event's "value" property is at least this. 0 fires on every event. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audience")
	float MinValue = 0.f;
};

/** What the SDK is doing right now, for a debug screen or a support ticket. */
USTRUCT(BlueprintType)
struct FImmutableAudienceStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Audience")
	bool bInitialized = false;

	UPROPERTY(BlueprintReadOnly, Category = "Audience")
	EImmutableConsentLevel Consent = EImmutableConsentLevel::None;

	UPROPERTY(BlueprintReadOnly, Category = "Audience")
	int32 QueuedOnDisk = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Audience")
	int32 ConsentSyncsPending = 0;

	/** False after a remote switch-off. */
	UPROPERTY(BlueprintReadOnly, Category = "Audience")
	bool bEnabled = true;

	/** Setup problems found at Init, in plain words. */
	UPROPERTY(BlueprintReadOnly, Category = "Audience")
	TArray<FString> Warnings;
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
