#pragma once

#include "CoreMinimal.h"

/**
 * Every widget name and log label in the sample, in one place so a test and the widgets cannot drift apart.
 *
 * Find a widget in the panel's tree and press a button in-process:
 *   Panel->WidgetTree->FindWidget<UButton>(FName(AudienceSampleNames::BtnInit))->OnClicked.Broadcast();
 *
 * The names follow the Unity sample (SampleAppUi.cs) wherever the control exists there.
 */
namespace AudienceSampleNames
{
// Tabs, and the panel each one shows
inline constexpr const TCHAR* TabSwitcher = TEXT("tab-switcher");
inline constexpr const TCHAR* TabSetup = TEXT("tab-setup");
inline constexpr const TCHAR* TabConsent = TEXT("tab-consent");
inline constexpr const TCHAR* TabTypedEvents = TEXT("tab-typed-events");
inline constexpr const TCHAR* TabIdentity = TEXT("tab-identity");
inline constexpr const TCHAR* TabUnreal = TEXT("tab-unreal");
inline constexpr const TCHAR* PanelSetup = TEXT("panel-setup");
inline constexpr const TCHAR* PanelConsent = TEXT("panel-consent");
inline constexpr const TCHAR* PanelTypedEvents = TEXT("panel-typed-events");
inline constexpr const TCHAR* PanelIdentity = TEXT("panel-identity");
inline constexpr const TCHAR* PanelUnreal = TEXT("panel-unreal");

// Setup fields
inline constexpr const TCHAR* PublishableKey = TEXT("publishable-key");
inline constexpr const TCHAR* InitialConsent = TEXT("initial-consent");
inline constexpr const TCHAR* BaseUrl = TEXT("base-url");
inline constexpr const TCHAR* Debug = TEXT("debug");
inline constexpr const TCHAR* TestMode = TEXT("test-mode");
inline constexpr const TCHAR* FlushInterval = TEXT("flush-interval");
inline constexpr const TCHAR* FlushSize = TEXT("flush-size");
inline constexpr const TCHAR* AutocaptureScenes = TEXT("autocapture-scenes");
inline constexpr const TCHAR* AutocaptureFirstLaunch = TEXT("autocapture-first-launch");
inline constexpr const TCHAR* AutocaptureAppUpdated = TEXT("autocapture-app-updated");
inline constexpr const TCHAR* AutocaptureButtonClicks = TEXT("autocapture-button-clicks");

// Lifecycle and consent buttons
inline constexpr const TCHAR* BtnInit = TEXT("btn-init");
inline constexpr const TCHAR* BtnFlush = TEXT("btn-flush");  // FlushAsync, logs the result
inline constexpr const TCHAR* BtnReset = TEXT("btn-reset");
inline constexpr const TCHAR* BtnShutdown = TEXT("btn-shutdown");
inline constexpr const TCHAR* BtnConsentNone = TEXT("btn-consent-none");
inline constexpr const TCHAR* BtnConsentAnon = TEXT("btn-consent-anon");
inline constexpr const TCHAR* BtnConsentFull = TEXT("btn-consent-full");

// Typed and preset event buttons. Their fields are named by TypedEventField below.
inline constexpr const TCHAR* BtnTypedSignUp = TEXT("btn-typed-sign-up");
inline constexpr const TCHAR* BtnTypedSignIn = TEXT("btn-typed-sign-in");
inline constexpr const TCHAR* BtnTypedEmailAcquired = TEXT("btn-typed-email-acquired");
inline constexpr const TCHAR* BtnTypedWishlistAdd = TEXT("btn-typed-wishlist-add");
inline constexpr const TCHAR* BtnTypedWishlistRemove = TEXT("btn-typed-wishlist-remove");
inline constexpr const TCHAR* BtnTypedPurchase = TEXT("btn-typed-purchase");
inline constexpr const TCHAR* BtnTypedProgression = TEXT("btn-typed-progression");
inline constexpr const TCHAR* BtnTypedResource = TEXT("btn-typed-resource");
inline constexpr const TCHAR* BtnTypedAchievementUnlocked = TEXT("btn-typed-achievement-unlocked");
inline constexpr const TCHAR* BtnTypedMilestoneReached = TEXT("btn-typed-milestone-reached");
inline constexpr const TCHAR* BtnTypedGamePageViewed = TEXT("btn-typed-game-page-viewed");
inline constexpr const TCHAR* BtnTypedLinkClicked = TEXT("btn-typed-link-clicked");

/**
 * The input for one field of a typed event: "typed-" + the event name + "-" + the field key, lower-cased, with every
 * underscore turned into a dash. TypedEventField("wishlist_add", "gameId") is "typed-wishlist-add-gameid".
 * The keys are in AudienceSampleEvents.cpp.
 */
inline FName TypedEventField(const FString& EventName, const FString& FieldKey)
{
	return FName(*(FString(TEXT("typed-")) + EventName.Replace(TEXT("_"), TEXT("-")) + TEXT("-") + FieldKey.ToLower().Replace(TEXT("_"), TEXT("-"))));
}

// Custom event
inline constexpr const TCHAR* CustomEventName = TEXT("custom-event-name");
inline constexpr const TCHAR* CustomEventProps = TEXT("custom-event-props");
inline constexpr const TCHAR* BtnCustomEvent = TEXT("btn-custom-event");  // TrackJson
inline constexpr const TCHAR* BtnCustomEventMap = TEXT("btn-custom-event-map");  // Track with a string map

// Identity
inline constexpr const TCHAR* IdentityId = TEXT("id-id");
inline constexpr const TCHAR* IdentityType = TEXT("id-type");
inline constexpr const TCHAR* IdentityTraits = TEXT("id-traits");
inline constexpr const TCHAR* TraitsUpdate = TEXT("traits-update");
inline constexpr const TCHAR* AliasFromId = TEXT("alias-from-id");
inline constexpr const TCHAR* AliasFromType = TEXT("alias-from-type");
inline constexpr const TCHAR* AliasToId = TEXT("alias-to-id");
inline constexpr const TCHAR* AliasToType = TEXT("alias-to-type");
inline constexpr const TCHAR* BtnIdentify = TEXT("btn-identify");
inline constexpr const TCHAR* BtnIdentifyTraits = TEXT("btn-identify-traits");
inline constexpr const TCHAR* BtnAlias = TEXT("btn-alias");
inline constexpr const TCHAR* IdentityUserId = TEXT("identity-user-id");
inline constexpr const TCHAR* IdentityIdentityType = TEXT("identity-identity-type");
inline constexpr const TCHAR* IdentityTraitsState = TEXT("identity-traits");
inline constexpr const TCHAR* IdentityAliases = TEXT("identity-aliases");

// Unreal extras
inline constexpr const TCHAR* UseBlueprintPath = TEXT("use-blueprint-path");  // checkbox: every button calls through reflection
inline constexpr const TCHAR* BtnFlushNoWait = TEXT("btn-flush-no-wait");  // Flush
inline constexpr const TCHAR* BtnInitSettings = TEXT("btn-init-settings");  // Init(), key and consent through Project Settings
inline constexpr const TCHAR* BtnEraseAndStop = TEXT("btn-erase-and-stop");
inline constexpr const TCHAR* BtnGetStatus = TEXT("btn-get-status");
inline constexpr const TCHAR* DeepLinkUrl = TEXT("deep-link-url");
inline constexpr const TCHAR* BtnDeepLink = TEXT("btn-deep-link");
inline constexpr const TCHAR* BtnBadUrl = TEXT("btn-bad-url");
inline constexpr const TCHAR* BtnRestoreUrl = TEXT("btn-restore-url");

// Status bar
inline constexpr const TCHAR* StatusInitialized = TEXT("status-initialized");
inline constexpr const TCHAR* StatusEndpoint = TEXT("status-endpoint");
inline constexpr const TCHAR* StatusConsent = TEXT("status-consent");
inline constexpr const TCHAR* StatusUser = TEXT("status-user");
inline constexpr const TCHAR* StatusSession = TEXT("status-session");
inline constexpr const TCHAR* StatusQueue = TEXT("status-queue");
inline constexpr const TCHAR* StatusEmptyText = TEXT("-");

// Log pane
inline constexpr const TCHAR* Log = TEXT("log");  // the scroll box that holds the rows
inline constexpr const TCHAR* LogCount = TEXT("log-count");
inline constexpr const TCHAR* BtnClearLog = TEXT("btn-clear-log");
inline constexpr const TCHAR* BtnCopyLog = TEXT("btn-copy-log");
}  // namespace AudienceSampleNames

/** The label of each log row. The shared ones are Unity's, so a test can wait for a row the same way. */
namespace AudienceSampleLogLabels
{
inline constexpr const TCHAR* Init = TEXT("INIT");
inline constexpr const TCHAR* InitSettings = TEXT("init(settings)");
inline constexpr const TCHAR* Flush = TEXT("flush()");
inline constexpr const TCHAR* FlushNoWait = TEXT("flush(no wait)");
inline constexpr const TCHAR* Reset = TEXT("reset()");
inline constexpr const TCHAR* Shutdown = TEXT("shutdown()");
inline constexpr const TCHAR* Track = TEXT("track()");
inline constexpr const TCHAR* SetConsent = TEXT("setConsent()");
inline constexpr const TCHAR* Identify = TEXT("identify()");
inline constexpr const TCHAR* IdentifyTraits = TEXT("identify(traits)");
inline constexpr const TCHAR* Alias = TEXT("alias()");
inline constexpr const TCHAR* EraseAndStop = TEXT("eraseAndStop()");
inline constexpr const TCHAR* GetStatus = TEXT("getStatus()");
inline constexpr const TCHAR* DeepLink = TEXT("handleDeepLink()");
inline constexpr const TCHAR* BadUrl = TEXT("offline(bad url)");
inline constexpr const TCHAR* RestoreUrl = TEXT("offline(restore url)");
inline constexpr const TCHAR* Sdk = TEXT("sdk");  // a line the SDK wrote to the engine log
inline constexpr const TCHAR* OnError = TEXT("onError");  // the SDK's OnError delegate
}  // namespace AudienceSampleLogLabels
