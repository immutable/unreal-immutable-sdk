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

/** Where the id passed to Identify or Alias comes from. */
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
	Custom UMETA(ToolTip = "Your own account system, for anything not listed.")
};

/** Where the player is in a progression step. */
UENUM(BlueprintType)
enum class EImmutableProgressionStatus : uint8
{
	Start UMETA(ToolTip = "The player began this step."),
	Complete UMETA(ToolTip = "The player finished this step."),
	Fail UMETA(ToolTip = "The player failed or gave up on this step.")
};

/** Which way a resource moved. */
UENUM(BlueprintType)
enum class EImmutableResourceFlow : uint8
{
	Source UMETA(ToolTip = "The player gained the resource (loot, a reward)."),
	Sink UMETA(ToolTip = "The player spent or lost the resource.")
};

UENUM(BlueprintType)
enum class EImmutableAchievementType : uint8
{
	None UMETA(ToolTip = "Do not send an achievement type."),
	Onboarding UMETA(ToolTip = "Introductory achievements tied to first-time player actions."),
	Progression UMETA(ToolTip = "Achievements tied to advancing through story or level content."),
	Mastery UMETA(ToolTip = "Skill or challenge based achievements."),
	Social UMETA(ToolTip = "Multiplayer or community achievements."),
	Collection UMETA(ToolTip = "Completionist achievements for gathering or finding items.")
};

/** The kind of failure reported on OnError. */
UENUM(BlueprintType)
enum class EImmutableAudienceErrorCode : uint8
{
	FlushFailed UMETA(ToolTip = "A send failed on the server side or with a wrong key. The events are kept and retried."),
	ValidationRejected UMETA(ToolTip = "The server rejected some or all events, or one was too large. Those events were dropped."),
	ConsentSyncFailed UMETA(ToolTip = "A consent change could not be sent to the backend. The new level is already applied here."),
	NetworkError UMETA(ToolTip = "No response: offline, timeout or DNS. The events are kept and retried."),
	ConsentPersistFailed UMETA(ToolTip = "The consent level could not be saved to disk, so the next launch may use the default consent."),
	EraseFailed UMETA(ToolTip = "A file that should be gone could not be deleted, for example a locked identity or queued event file. The SDK never sends or reuses it and tries to delete it again at the next start and before consent is raised.")
};
