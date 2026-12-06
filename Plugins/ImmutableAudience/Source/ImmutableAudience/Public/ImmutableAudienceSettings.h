#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "ImmutableAudienceTypes.h"
#include "ImmutableAudienceSettings.generated.h"

/** Project Settings > Plugins > Immutable Audience. Stored in DefaultGame.ini. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Immutable Audience"))
class IMMUTABLEAUDIENCE_API UImmutableAudienceSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UImmutableAudienceSettings();

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/** Publishable key from the Immutable Hub. Safe to ship in the game. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience")
	FString PublishableKey;

	/** Start the SDK when the game instance starts. Turn off to call Init yourself, for example after a consent screen. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience")
	bool bAutoInit = true;

	/** Consent used until the player chooses. A saved choice always wins. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience")
	EImmutableConsentLevel DefaultConsent = EImmutableConsentLevel::None;

	/** Where the game is sold: steam, epic, gog, itch, standalone. Lower-cased before sending. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience")
	FString DistributionPlatform;

	/** Tags events as test events so they stay out of production dashboards. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience")
	bool bTestMode = false;

	UPROPERTY(Config, EditAnywhere, Category = "Audience|Advanced", meta = (ClampMin = "1"))
	int32 FlushIntervalSeconds = 5;

	UPROPERTY(Config, EditAnywhere, Category = "Audience|Advanced", meta = (ClampMin = "1"))
	int32 FlushSize = 20;

	/** Overrides the API host. Leave empty for production. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Advanced")
	FString BaseUrl;

	/**
	 * A pause (desktop focus loss, mobile background) longer than this many seconds ends the session on resume and starts a
	 * new one. 30 matches the Unity SDK, where it is fixed.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Advanced", meta = (ClampMin = "1"))
	int32 SessionPauseTimeoutSeconds = 30;

	/**
	 * Extra or replacement members of every message's "context", for example a timezone you want reported as is. Applied
	 * after the automatic userAgent, timezone, locale and screen.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Advanced")
	TMap<FString, FString> ContextOverrides;

	/**
	 * Run in the editor and Play In Editor. Off by default so editor sessions never reach your dashboards (the SDK does not
	 * start at all). Dedicated servers and commandlets never run it. With this on, every PIE client gets its own queue,
	 * identity and consent files under Saved/ImmutableAudiencePIE/, so two clients never share state.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Advanced")
	bool bEnableInEditor = false;

	UPROPERTY(Config, EditAnywhere, Category = "Audience|Advanced")
	bool bTrackFirstLaunch = true;

	UPROPERTY(Config, EditAnywhere, Category = "Audience|Advanced")
	bool bTrackAppUpdated = true;

	/**
	 * iOS: sends ATT status and SKAdNetwork registration (Anonymous and Full), plus the IDFA when ATT is authorized (Full).
	 * Android: sends the advertising ID and install referrer (Full), from the launch after they are fetched.
	 * Never prompts for ATT. Off by default; on Android it also adds the AD_ID permission and two Play dependencies.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Mobile")
	bool bEnableMobileAttribution = false;

	/** Events that are never sent, by name. Lets you silence a noisy event without a new build. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience")
	TArray<FString> BlockedEvents;

	/** Events that send a SKAdNetwork conversion value, so the mapping lives in settings, not code. iOS only; needs mobile attribution. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Mobile")
	TArray<FImmutableSkanRule> SkanRules;

	/**
	 * Fetch switches from the Audience service at start (it can switch tracking off, block events, slow the flush and set SKAdNetwork rules; it can never add tracking). PROPOSED endpoint: it does not exist yet, so leave this off until it does.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Audience")
	bool bFetchRemoteConfig = false;

	/** iOS: hold game_launch up to this many seconds while the ATT prompt is unanswered, so it can carry the answer. 0 sends at once. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Mobile", meta = (ClampMin = "0", ClampMax = "10", EditCondition = "bEnableMobileAttribution"))
	float AttWaitSeconds = 0.f;

	/**
	 * Forward links that open the app to HandleDeepLink automatically: a command-line URL (desktop), iOS open-URL, and on
	 * Android the GameActivity intent (injected through the UPL). Off by default because the Android part edits
	 * GameActivity and has never been built in an engine. Your app still has to register its own URL scheme.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Mobile")
	bool bCaptureDeepLinks = false;
};
