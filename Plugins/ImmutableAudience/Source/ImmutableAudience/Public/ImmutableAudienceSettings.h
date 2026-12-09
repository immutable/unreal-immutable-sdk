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
	 * Run in the editor and Play In Editor. Off by default so editor sessions never reach your dashboards (the SDK does not
	 * start at all). Dedicated servers and commandlets never run it. With this on, every PIE client gets its own queue,
	 * identity and consent files under Saved/ImmutableAudiencePIE/, so two clients never share state.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Advanced")
	bool bEnableInEditor = false;

	/**
	 * Sends first_launch once per install. Leave the sample rate at 1: a player sampled out never sends it later.
	 * The limits below apply to each group of automatic events: whether it is on, the most events it sends per session
	 * (later ones are dropped, 0 sends none), and the share of sessions that send it (0 to 1, decided once per session).
	 * Each group also needs at least Anonymous consent. Defaults match the Unity SDK.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Automatic Events")
	bool bTrackFirstLaunch = true;

	/** The most first_launch events one session sends. Later ones are dropped; 0 sends none. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Automatic Events", meta = (ClampMin = "0", EditCondition = "bTrackFirstLaunch"))
	int32 FirstLaunchMaxPerSession = 1;

	/** The share of sessions that send first_launch events, 0 to 1. Decided once per session. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Automatic Events", meta = (ClampMin = "0", ClampMax = "1", EditCondition = "bTrackFirstLaunch"))
	double FirstLaunchSampleRate = 1.0;

	/** Sends app_updated on the first launch after the game version (Project Settings > Project Version) changes. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Automatic Events")
	bool bTrackAppUpdated = true;

	/** The most app_updated events one session sends. Later ones are dropped; 0 sends none. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Automatic Events", meta = (ClampMin = "0", EditCondition = "bTrackAppUpdated"))
	int32 AppUpdatedMaxPerSession = 1;

	/** The share of sessions that send app_updated events, 0 to 1. Decided once per session. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Automatic Events", meta = (ClampMin = "0", ClampMax = "1", EditCondition = "bTrackAppUpdated"))
	double AppUpdatedSampleRate = 1.0;

	/**
	 * Sends scene_loaded when a map loads (with scene_name, load_mode and previous_scene_name) and when a streamed-in
	 * sublevel appears, and scene_unloaded when that sublevel goes away. Map names are sent as they are: do not put player
	 * data in them.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Automatic Events")
	bool bTrackLevelEvents = true;

	/** The most scene_loaded and scene_unloaded events one session sends, together. Later ones are dropped; 0 sends none. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Automatic Events", meta = (ClampMin = "0", EditCondition = "bTrackLevelEvents"))
	int32 LevelEventsMaxPerSession = 50;

	/** The share of sessions that send scene_loaded and scene_unloaded events, 0 to 1. Decided once per session. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Automatic Events", meta = (ClampMin = "0", ClampMax = "1", EditCondition = "bTrackLevelEvents"))
	double LevelEventsSampleRate = 1.0;

	/**
	 * Sends button_clicked when a player clicks or taps a UMG button, with element_id (the widget name), element_type
	 * (button) and scene_name (the current map). Off by default. Name your buttons: the name is sent, never the label, so a
	 * name such as BuyDragonSwordButton can reveal unreleased content.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Automatic Events")
	bool bTrackButtonClicks = false;

	/** The most button_clicked events one session sends. Later ones are dropped; 0 sends none. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Automatic Events", meta = (ClampMin = "0", EditCondition = "bTrackButtonClicks"))
	int32 ButtonClicksMaxPerSession = 50;

	/** The share of sessions that send button_clicked events, 0 to 1. Decided once per session. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Automatic Events", meta = (ClampMin = "0", ClampMax = "1", EditCondition = "bTrackButtonClicks"))
	double ButtonClicksSampleRate = 1.0;

	/**
	 * iOS: sends ATT status and SKAdNetwork registration (Anonymous and Full), plus the IDFA when ATT is authorized (Full).
	 * Android: sends the advertising ID and install referrer (Full), from the launch after they are fetched.
	 * Never prompts for ATT. Off by default; on Android it also adds the AD_ID permission and two Play dependencies.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Mobile")
	bool bEnableMobileAttribution = false;

	/** iOS: hold game_launch up to this many seconds while the ATT prompt is unanswered, so it can carry the answer. 0 sends at once. */
	UPROPERTY(Config, EditAnywhere, Category = "Audience|Mobile", meta = (ClampMin = "0", ClampMax = "10", EditCondition = "bEnableMobileAttribution"))
	float AttWaitSeconds = 0.f;
};
