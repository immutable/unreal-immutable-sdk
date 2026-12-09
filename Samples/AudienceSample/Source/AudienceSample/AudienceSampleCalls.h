#pragma once

#include "CoreMinimal.h"
#include "ImmutableAudienceSubsystem.h"
#include "ImmutableAudienceTypes.h"

/**
 * Every public Audience call, made one of two ways. The C++ path calls the subsystem directly. The Blueprint path does
 * what a Blueprint node does: find the UFUNCTION by name, fill a parameter buffer, call ProcessEvent. Both end in the
 * same subsystem function, so the log shows the same behaviour for either.
 *
 * A call returns what the SDK returned. A call that returns nothing (Shutdown, Reset...) returns true once it was made.
 * On the Blueprint path a missing function or parameter name returns false with the reason in GetRouteError().
 */
class FAudienceSdkCalls
{
public:
	FAudienceSdkCalls(UImmutableAudienceSubsystem& InSdk, bool bInBlueprintPath) : Sdk(InSdk), bBlueprintPath(bInBlueprintPath) {}

	const FString& GetRouteError() const { return RouteError; }
	bool IsBlueprintPath() const { return bBlueprintPath; }

	bool Init();
	bool InitWithKey(const FString& PublishableKey, EImmutableConsentLevel Consent);
	bool Shutdown();
	bool Reset();
	bool SetConsent(EImmutableConsentLevel Level);
	bool EraseAndStop();
	bool Flush();
	/** Reports through Receiver's HandlerName, a UFUNCTION taking (bool bSuccess, const FString& Error). */
	bool FlushAsync(UObject& Receiver, FName HandlerName);
	bool GetStatus(FImmutableAudienceStatus& Out);

	bool Track(const FString& EventName, const TMap<FString, FString>& Properties);
	bool TrackJson(const FString& EventName, const FString& PropertiesJson);
	bool TrackPurchase(const FString& Currency, const FString& Value, const FString& ItemId, const FString& ItemName, int32 Quantity, const FString& TransactionId);
	bool TrackProgression(EImmutableProgressionStatus Status, const FString& World, const FString& Level, const FString& Stage, int32 Score, float DurationSec);
	bool TrackResource(EImmutableResourceFlow Flow, const FString& Currency, float Amount, const FString& ItemType, const FString& ItemId);
	bool TrackAchievementUnlocked(const FString& AchievementId, const FString& AchievementName, EImmutableAchievementType AchievementType);
	bool TrackMilestoneReached(const FString& Name);

	bool Identify(const FString& UserId, EImmutableIdentityType IdentityType, const TMap<FString, FString>& Traits);
	bool Alias(const FString& FromId, EImmutableIdentityType FromType, const FString& ToId, EImmutableIdentityType ToType);
	bool HandleDeepLink(const FString& Url);

private:
	UImmutableAudienceSubsystem& Sdk;
	bool bBlueprintPath;
	FString RouteError;
};
