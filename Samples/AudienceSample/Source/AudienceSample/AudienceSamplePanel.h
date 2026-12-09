#pragma once

#include "CoreMinimal.h"
#include "AudienceSampleOptions.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Containers/Ticker.h"
#include "ImmutableAudienceTypes.h"
#include "AudienceSamplePanel.generated.h"

class FAudienceSampleLogTap;
class FAudienceSdkCalls;
class UButton;
class UCheckBox;
class UComboBoxString;
class UEditableTextBox;
class UGameInstance;
class UImmutableAudienceSubsystem;
class UPanelWidget;
class UTextBlock;
class UVerticalBox;
class UWrapBox;

enum class EAudienceLogKind : uint8
{
	Ok,
	Warn,
	Err,
	Info
};

enum class EAudienceLogSource : uint8
{
	App,
	Sdk
};

/** One row of the log pane. */
struct FAudienceLogEntry
{
	FString Time;
	FString Label;
	FString Detail;
	EAudienceLogKind Kind = EAudienceLogKind::Info;
	EAudienceLogSource Source = EAudienceLogSource::App;
};

/** The plugin settings the panel overwrites for an Init, so they can be put back when the game ends. */
struct FAudienceSettingsSnapshot
{
	FString PublishableKey;
	EImmutableConsentLevel DefaultConsent = EImmutableConsentLevel::None;
	FString BaseUrl;
	bool bTestMode = false;
	int32 FlushIntervalSeconds = 0;
	int32 FlushSize = 0;
	bool bTrackLevelEvents = false;
	bool bTrackFirstLaunch = false;
	bool bTrackAppUpdated = false;
	bool bTrackButtonClicks = false;
};

/** Runs a closure when a UButton is clicked. A dynamic delegate needs a UFUNCTION, so each button gets one of these. */
UCLASS()
class AUDIENCESAMPLE_API UAudienceSampleClick : public UObject
{
	GENERATED_BODY()

public:
	TFunction<void()> Action;

	UFUNCTION()
	void Fire();
};

/**
 * The sample's whole screen, built in C++ with no asset: a status bar, four tabs of controls that mirror the Unity
 * sample plus one of Unreal extras, and the log pane. Every control is named in AudienceSampleNames.h.
 */
UCLASS()
class AUDIENCESAMPLE_API UAudienceSamplePanel : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Fills the fields from the options, starts listening to the SDK and, with bAutoInit, presses Init. */
	void Setup(UGameInstance* InGameInstance, const FAudienceSampleOptions& InOptions);

	const TArray<FAudienceLogEntry>& GetLog() const { return LogEntries; }

	/** Puts back the plugin settings that an Init overwrote. Safe to call twice. */
	void RestoreSettings();

	/** The widget with this name, or null. Tests use the same lookup to find a button and broadcast its OnClicked. */
	template <typename T>
	T* FindNamed(const TCHAR* Name) const
	{
		return WidgetTree ? WidgetTree->FindWidget<T>(FName(Name)) : nullptr;
	}

	virtual void NativeOnInitialized() override;
	virtual void NativeDestruct() override;

	UFUNCTION()
	void HandleFlushComplete(bool bSuccess, const FString& Error);

	UFUNCTION()
	void HandleSdkError(EImmutableAudienceErrorCode Code, const FString& Message);

	/** Bound to every combo box, so its closed and open rows use the sample's font and colour. */
	UFUNCTION()
	UWidget* GenerateChoiceRow(FString Item);

private:
	// Building the screen (AudienceSamplePanel.cpp)
	void BuildUi();
	void BuildStatusBar(UVerticalBox& Page);
	void BuildSetupTab(UVerticalBox& Tab);
	void BuildConsentTab(UVerticalBox& Tab);
	void BuildEventsTab(UVerticalBox& Tab);
	void BuildIdentityTab(UVerticalBox& Tab);
	void BuildUnrealTab(UVerticalBox& Tab);
	void BuildLogColumn(UVerticalBox& Column);

	UTextBlock* MakeText(const FString& Value, int32 Size, const FLinearColor& Color, const TCHAR* Name, bool bWrap);
	void MakeHeading(UPanelWidget& Parent, const FString& Value);
	void MakeNote(UPanelWidget& Parent, const FString& Value);
	UWrapBox* MakeRow(UPanelWidget& Parent);
	UButton* MakeButton(UPanelWidget& Parent, const FString& Label, const TCHAR* Name, TFunction<void()> OnClick);
	UEditableTextBox* MakeField(UPanelWidget& Parent, const FString& Label, const TCHAR* Name, const FString& Hint, const FString& Initial);
	UCheckBox* MakeToggle(UPanelWidget& Parent, const FString& Label, const TCHAR* Name, bool bChecked);
	UComboBoxString* MakeChoice(UPanelWidget& Parent, const FString& Label, const TCHAR* Name, const TArray<FString>& Choices, const FString& Selected);
	// A collapsed-by-default section. Returns its body, which keeps its children in the widget tree while collapsed.
	UVerticalBox* MakeSection(UPanelWidget& Parent, const FString& Title);
	UVerticalBox* MakeTab(const TCHAR* PanelName);
	void ShowTab(int32 Index);

	// What the controls hold (AudienceSamplePanel.cpp)
	FString TextOf(const TCHAR* Name) const;
	void SetTextOf(const TCHAR* Name, const FString& Value);
	bool IsChecked(const TCHAR* Name) const;
	FString ChoiceOf(const TCHAR* Name) const;

	// Actions (AudienceSamplePanelActions.cpp)
	UImmutableAudienceSubsystem* GetSdk() const;
	bool UseBlueprintPath() const;
	void ApplySettings(const FString& BaseUrl);
	// bNeedsRunning: log an error instead of calling when the SDK is not initialised, for calls it would silently ignore.
	void Act(const TCHAR* Label, TFunctionRef<EAudienceLogKind(FAudienceSdkCalls&, FString&)> Body, bool bNeedsRunning = false);
	void OnInit(bool bFromSettings);
	void OnShutdown();
	void OnReset();
	void OnFlush();
	void OnFlushNoWait();
	void OnConsent(EImmutableConsentLevel Level);
	void OnSendEvent(int32 SpecIndex);
	void OnCustomEvent(bool bAsStringMap);
	void OnIdentify();
	void OnIdentifyTraits();
	void OnAlias();
	void OnEraseAndStop();
	void OnGetStatus();
	void OnDeepLink();
	void OnPointAtUrl(bool bBad);
	void OnCopyLog();
	void OnClearLog();
	bool CheckConsentForTrack(FString& Problem) const;
	void ClearIdentityMirror();

	// The log pane and the status bar
	void AppendLog(const FString& Label, const FString& Detail, EAudienceLogKind Kind, EAudienceLogSource Source = EAudienceLogSource::App);
	bool Refresh(float DeltaTime);
	void DrainLogTap();
	void UpdateStatus();
	void SetStatusText(const TCHAR* Name, const FString& Value);

	TWeakObjectPtr<UGameInstance> GameInstance;
	FAudienceSampleOptions Options;

	/** Keeps every click closure alive, since a button only holds a weak reference to its handler. */
	UPROPERTY()
	TArray<TObjectPtr<UAudienceSampleClick>> Clicks;

	TArray<FAudienceLogEntry> LogEntries;
	TSharedPtr<FAudienceSampleLogTap> LogTap;
	FTSTicker::FDelegateHandle TickHandle;
	bool bScrollPending = false;

	TSharedPtr<FAudienceSettingsSnapshot> SavedSettings;

	/** What the SDK was last started against, for the status bar. */
	FString ActiveBaseUrl;
	FString MirrorTraits;
	TArray<FString> MirrorAliases;
};
