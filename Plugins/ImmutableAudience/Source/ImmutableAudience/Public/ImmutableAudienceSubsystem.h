#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "ImmutableAudienceTypes.h"
#include "ImmutableAudienceSubsystem.generated.h"

namespace imtbl::audience
{
class Client;
}

class ULevel;
class UWorld;

/** Result of the iOS tracking prompt: notDetermined, restricted, denied or authorized. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FImmutableAudienceOnTrackingPrompt, const FString&, Status);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FImmutableAudienceOnError, EImmutableAudienceErrorCode, Code, const FString&, Message);
/** Result of FlushAsync: bSuccess is true when every queued event was sent, otherwise Error says what stopped it. */
DECLARE_DYNAMIC_DELEGATE_TwoParams(FImmutableAudienceOnFlushComplete, bool, bSuccess, const FString&, Error);

/**
 * Immutable Audience for one game instance. Starts itself from Project Settings when
 * "Auto Init" is on. Everything runs on the game thread; no webview is involved.
 *
 * Blueprint: Get Game Instance Subsystem (Immutable Audience Subsystem), then Track etc.
 * C++:       GetGameInstance()->GetSubsystem<UImmutableAudienceSubsystem>()->Track(...)
 */
UCLASS()
class IMMUTABLEAUDIENCE_API UImmutableAudienceSubsystem : public UGameInstanceSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	/** False for dedicated servers and commandlets, and for the editor and PIE unless Enable In Editor is on. GetSubsystem then returns null. */
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override;
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual TStatId GetStatId() const override;

	/** Starts the SDK from Project Settings. Needed only when Auto Init is off. Returns false and logs if the key is missing. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	bool Init();

	/** Starts the SDK with an explicit key, overriding Project Settings. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	bool InitWithKey(const FString& PublishableKey, EImmutableConsentLevel Consent);

	/**
	 * Stops the SDK: ends the session and saves unsent events to disk, where the next Init or launch sends them. Init works
	 * again afterwards. To send them first, call FlushAsync and call Shutdown from its callback.
	 */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	void Shutdown();

	UFUNCTION(BlueprintPure, Category = "Immutable|Audience")
	bool IsInitialized() const;

	/** The current session id, empty at consent None or before Init. The SDK starts and ends sessions itself. */
	UFUNCTION(BlueprintPure, Category = "Immutable|Audience")
	FString GetSessionId() const;

	/** The user id from the last Identify. Empty after Reset, below Full consent, and before Init. */
	UFUNCTION(BlueprintPure, Category = "Immutable|Audience")
	FString GetUserId() const;

	/** The identity type from the last Identify. Returns false, and leaves OutIdentityType alone, when there is none (see GetUserId). */
	UFUNCTION(BlueprintPure, Category = "Immutable|Audience")
	bool GetCurrentIdentityType(EImmutableIdentityType& OutIdentityType) const;

	/** Sends a custom event. Values are strings; use TrackJson for numbers and booleans. Returns false (and logs) if the arguments are invalid. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	bool Track(const FString& EventName, const TMap<FString, FString>& Properties);  // string values only; use TrackJson for numbers and booleans

	/** Sends a custom event with properties given as a JSON object, for example {"level":3,"won":true}. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	bool TrackJson(const FString& EventName, const FString& PropertiesJson);

	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience|Events")
	bool TrackPurchase(const FString& Currency, const FString& Value, const FString& ItemId, const FString& ItemName, int32 Quantity, const FString& TransactionId);

	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience|Events")
	bool TrackProgression(EImmutableProgressionStatus Status, const FString& World, const FString& Level, const FString& Stage, int32 Score, float DurationSec);

	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience|Events")
	bool TrackResource(EImmutableResourceFlow Flow, const FString& Currency, float Amount, const FString& ItemType, const FString& ItemId);

	/** AchievementType is optional: leave it at None to send only the id and name. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience|Events")
	bool TrackAchievementUnlocked(const FString& AchievementId, const FString& AchievementName, EImmutableAchievementType AchievementType = EImmutableAchievementType::None);

	/** Sent as the property milestone_name (a bare "name" would be read as the player's name). */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience|Events")
	bool TrackMilestoneReached(const FString& Name);

	/** Attaches a known player id to later events. Needs Full consent; below that the call is ignored. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	bool Identify(const FString& UserId, EImmutableIdentityType IdentityType, const TMap<FString, FString>& Traits);

	/** Links two ids for the same player. Needs Full consent. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	bool Alias(const FString& FromId, EImmutableIdentityType FromType, const FString& ToId, EImmutableIdentityType ToType);

	/** Logs the player out: drops unsent events, rotates the anonymous id, starts a new session. Call Flush first to keep queued events. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	void Reset();

	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	void SetConsent(EImmutableConsentLevel Level);

	/** Delete my data: consent becomes None, identifiers are deleted and every unsent event is dropped. Call Flush first to keep queued events. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	void EraseAndStop();

	/** Forward links that open the app. Sends only allow-listed campaign parameters (UTM; ad-network click IDs at Full consent), never the URL. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	bool HandleDeepLink(const FString& Url);

	/** iOS 14+: shows Apple's tracking prompt (your Info.plist needs NSUserTrackingUsageDescription), then reports the answer on OnTrackingPromptResult and sends tracking_authorization_changed. The SDK never shows the prompt by itself. Returns false where there is no prompt. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	bool RequestTrackingAuthorization();

	UPROPERTY(BlueprintAssignable, Category = "Immutable|Audience")
	FImmutableAudienceOnTrackingPrompt OnTrackingPromptResult;

	/** iOS: sends a SKAdNetwork conversion value (FineValue 0-63; Apple only accepts a higher value than the last one in a postback window). CoarseValue and bLockWindow need iOS 16.1+ (older systems send the fine value); locking the window needs a coarse value. Works at Anonymous and Full consent, does nothing at None, with attribution off, or off iOS. Returns false for an out-of-range value. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	bool UpdateSkanConversionValue(int32 FineValue, EImmutableSkanCoarseValue CoarseValue = EImmutableSkanCoarseValue::None, bool bLockWindow = false);

	/** Consent, queue and setup warnings, for a debug screen. */
	UFUNCTION(BlueprintPure, Category = "Immutable|Audience")
	FImmutableAudienceStatus GetStatus() const;

	/** iOS: call after the ATT prompt resolves so tracking_authorization_changed can be sent. No effect elsewhere or with attribution off. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	void NotifyTrackingAuthorizationChanged();

	UFUNCTION(BlueprintPure, Category = "Immutable|Audience")
	EImmutableConsentLevel GetConsent() const;

	/** Sends everything queued now. Events are also sent automatically every few seconds. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	void Flush();

	/**
	 * Sends everything queued, then calls OnComplete once, on the game thread. bSuccess is false, with the reason in Error,
	 * when events were left queued (offline, server error, waiting out a retry), a batch was rejected, or the SDK is not
	 * initialised. Events that did not go out stay queued and are retried.
	 */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Audience")
	void FlushAsync(const FImmutableAudienceOnFlushComplete& OnComplete);

	/** The same for C++: pass a lambda. */
	void FlushAsync(TFunction<void(bool bSuccess, const FString& Error)> OnComplete);

	/** Failures that are not the caller's fault: rejected batches, offline, consent sync. */
	UPROPERTY(BlueprintAssignable, Category = "Immutable|Audience")
	FImmutableAudienceOnError OnError;

private:
	void TryIdentifySteamUser();
	bool StartClient(const FString& Key, EImmutableConsentLevel Consent, bool bFromSettings);
	void BindLifecycle();
	void UnbindLifecycle();
	void HandlePause();
	void HandleResume();
	void HandleBackground();
	void HandlePostLoadMap(UWorld* World);
	void HandleLevelAdded(ULevel* Level, UWorld* World);
	void HandleLevelRemoved(ULevel* Level, UWorld* World);
	bool IsOwnWorld(const UWorld* World) const;
	void StartButtonCapture();
	void StopButtonCapture();

	struct FImpl;
	TSharedPtr<FImpl> Impl;

	FDelegateHandle PauseHandle, ResumeHandle, BackgroundHandle, ForegroundHandle, TerminateHandle;
	FDelegateHandle PostLoadMapHandle, LevelAddedHandle, LevelRemovedHandle;
	TWeakObjectPtr<const UWorld> MapWorld;  // the world whose map load was last reported
};
