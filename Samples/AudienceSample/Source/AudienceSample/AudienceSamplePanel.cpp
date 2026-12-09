#include "AudienceSamplePanel.h"

#include "AudienceSampleEvents.h"
#include "AudienceSampleLogTap.h"
#include "AudienceSampleNames.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/ComboBoxString.h"
#include "Components/EditableTextBox.h"
#include "Components/ExpandableArea.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/PanelSlot.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WidgetSwitcher.h"
#include "Components/WrapBox.h"
#include "Components/WrapBoxSlot.h"
#include "Engine/GameInstance.h"
#include "ImmutableAudienceSubsystem.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"

namespace Names = AudienceSampleNames;

namespace
{
const FLinearColor PageColor(0.04f, 0.05f, 0.07f, 1.f);
const FLinearColor CardColor(0.09f, 0.10f, 0.14f, 1.f);
const FLinearColor InkColor(0.93f, 0.95f, 0.98f, 1.f);
const FLinearColor DimColor(0.60f, 0.65f, 0.72f, 1.f);
const FLinearColor AccentColor(0.16f, 0.38f, 0.78f, 1.f);
const FLinearColor TabColor(0.20f, 0.23f, 0.30f, 1.f);

void Pad(UPanelSlot* Slot, const FMargin& Margin)
{
	if (UVerticalBoxSlot* Vertical = Cast<UVerticalBoxSlot>(Slot))
	{
		Vertical->SetPadding(Margin);
	}
	else if (UHorizontalBoxSlot* Horizontal = Cast<UHorizontalBoxSlot>(Slot))
	{
		Horizontal->SetPadding(Margin);
	}
	else if (UWrapBoxSlot* Wrap = Cast<UWrapBoxSlot>(Slot))
	{
		Wrap->SetPadding(Margin);
	}
	else if (UScrollBoxSlot* Scroll = Cast<UScrollBoxSlot>(Slot))
	{
		Scroll->SetPadding(Margin);
	}
}

FSlateChildSize Fill(float Share)
{
	FSlateChildSize Size(ESlateSizeRule::Fill);
	Size.Value = Share;
	return Size;
}

constexpr int32 FieldFontSize = 12;
const FMargin FieldPadding(8.f, 5.f);

FSlateBrush FieldBrush(const FLinearColor& Outline)
{
	return FSlateRoundedBoxBrush(CardColor, 4.f, Outline, 1.f);
}

// The hint is drawn in the text colour at 35% alpha, so it needs no style of its own.
void ApplyFieldStyle(UEditableTextBox& Box)
{
	FEditableTextBoxStyle Style = Box.WidgetStyle;
	Style.BackgroundImageNormal = FieldBrush(TabColor);
	Style.BackgroundImageHovered = FieldBrush(DimColor);
	Style.BackgroundImageFocused = FieldBrush(AccentColor);
	Style.BackgroundImageReadOnly = FieldBrush(TabColor);
	Style.BackgroundColor = FSlateColor(FLinearColor::White);
	Style.ForegroundColor = FSlateColor(InkColor);
	Style.FocusedForegroundColor = FSlateColor(InkColor);
	Style.TextStyle.ColorAndOpacity = FSlateColor(InkColor);
	Style.TextStyle.Font = FCoreStyle::GetDefaultFontStyle("Regular", FieldFontSize);
	Style.Padding = FieldPadding;
	Box.WidgetStyle = Style;
}

void ApplyChoiceStyle(UComboBoxString& Combo)
{
	FComboBoxStyle Style = Combo.GetWidgetStyle();
	FButtonStyle& Button = Style.ComboButtonStyle.ButtonStyle;
	Button.Normal = FieldBrush(TabColor);
	Button.Hovered = FieldBrush(DimColor);
	Button.Pressed = FieldBrush(AccentColor);
	Style.ComboButtonStyle.MenuBorderBrush = FieldBrush(TabColor);
	Combo.SetWidgetStyle(Style);
	Combo.SetContentPadding(FieldPadding);

	FTableRowStyle Rows = Combo.GetItemStyle();
	const FSlateBrush Selected = FSlateColorBrush(AccentColor);
	Rows.ActiveBrush = Selected;
	Rows.ActiveHoveredBrush = Selected;
	Rows.InactiveBrush = Selected;
	Rows.InactiveHoveredBrush = Selected;
	Combo.SetItemStyle(Rows);

	// The arrow takes this colour. The engine only sets it in the constructor and has no setter, but the widget is not built yet.
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Combo.ForegroundColor = FSlateColor(InkColor);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}
}  // namespace

void UAudienceSampleClick::Fire()
{
	if (Action)
	{
		Action();
	}
}

void UAudienceSamplePanel::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	BuildUi();
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UAudienceSamplePanel::Refresh), 0.25f);
}

void UAudienceSamplePanel::NativeDestruct()
{
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	if (UImmutableAudienceSubsystem* Sdk = GetSdk())
	{
		Sdk->OnError.RemoveAll(this);
	}
	LogTap.Reset();
	RestoreSettings();
	Super::NativeDestruct();
}

// building

UTextBlock* UAudienceSamplePanel::MakeText(const FString& Value, int32 Size, const FLinearColor& Color, const TCHAR* Name, bool bWrap)
{
	UTextBlock* Block = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), Name ? FName(Name) : NAME_None);
	Block->SetText(FText::FromString(Value));
	Block->SetFont(FCoreStyle::GetDefaultFontStyle("Regular", Size));
	Block->SetColorAndOpacity(FSlateColor(Color));
	Block->SetAutoWrapText(bWrap);
	return Block;
}

void UAudienceSamplePanel::MakeHeading(UPanelWidget& Parent, const FString& Value)
{
	Pad(Parent.AddChild(MakeText(Value, 11, DimColor, nullptr, false)), FMargin(0.f, 14.f, 0.f, 4.f));
}

void UAudienceSamplePanel::MakeNote(UPanelWidget& Parent, const FString& Value)
{
	Pad(Parent.AddChild(MakeText(Value, 10, DimColor, nullptr, true)), FMargin(0.f, 2.f, 0.f, 4.f));
}

UWrapBox* UAudienceSamplePanel::MakeRow(UPanelWidget& Parent)
{
	UWrapBox* Row = WidgetTree->ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), NAME_None);
	Row->SetInnerSlotPadding(FVector2D(6.0, 6.0));
	Pad(Parent.AddChild(Row), FMargin(0.f, 4.f, 0.f, 4.f));
	return Row;
}

UButton* UAudienceSamplePanel::MakeButton(UPanelWidget& Parent, const FString& Label, const TCHAR* Name, TFunction<void()> OnClick)
{
	UButton* Button = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), FName(Name));
	FButtonStyle Style = Button->GetStyle();
	Style.NormalPadding = FMargin(10.f, 6.f);
	Style.PressedPadding = FMargin(10.f, 7.f, 10.f, 5.f);
	Button->SetStyle(Style);
	Button->SetBackgroundColor(AccentColor);
	Button->SetContent(MakeText(Label, 11, InkColor, nullptr, false));

	UAudienceSampleClick* Click = NewObject<UAudienceSampleClick>(this);
	Click->Action = MoveTemp(OnClick);
	Clicks.Add(Click);
	Button->OnClicked.AddDynamic(Click, &UAudienceSampleClick::Fire);

	Parent.AddChild(Button);
	return Button;
}

UEditableTextBox* UAudienceSamplePanel::MakeField(UPanelWidget& Parent, const FString& Label, const TCHAR* Name, const FString& Hint, const FString& Initial)
{
	Pad(Parent.AddChild(MakeText(Label, 10, DimColor, nullptr, false)), FMargin(0.f, 8.f, 0.f, 2.f));
	UEditableTextBox* Box = WidgetTree->ConstructWidget<UEditableTextBox>(UEditableTextBox::StaticClass(), FName(Name));
	ApplyFieldStyle(*Box);
	Box->SetHintText(FText::FromString(Hint));
	Box->SetText(FText::FromString(Initial));
	Parent.AddChild(Box);
	return Box;
}

UCheckBox* UAudienceSamplePanel::MakeToggle(UPanelWidget& Parent, const FString& Label, const TCHAR* Name, bool bChecked)
{
	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), NAME_None);
	UCheckBox* Check = WidgetTree->ConstructWidget<UCheckBox>(UCheckBox::StaticClass(), FName(Name));
	Check->SetIsChecked(bChecked);
	Row->AddChildToHorizontalBox(Check);
	UHorizontalBoxSlot* TextSlot = Row->AddChildToHorizontalBox(MakeText(Label, 11, InkColor, nullptr, false));
	TextSlot->SetPadding(FMargin(8.f, 0.f, 0.f, 0.f));
	TextSlot->SetVerticalAlignment(VAlign_Center);
	Pad(Parent.AddChild(Row), FMargin(0.f, 4.f, 0.f, 4.f));
	return Check;
}

UComboBoxString* UAudienceSamplePanel::MakeChoice(UPanelWidget& Parent, const FString& Label, const TCHAR* Name, const TArray<FString>& Choices, const FString& Selected)
{
	Pad(Parent.AddChild(MakeText(Label, 10, DimColor, nullptr, false)), FMargin(0.f, 8.f, 0.f, 2.f));
	UComboBoxString* Combo = WidgetTree->ConstructWidget<UComboBoxString>(UComboBoxString::StaticClass(), FName(Name));
	for (const FString& Choice : Choices)
	{
		Combo->AddOption(Choice);
	}
	Combo->SetSelectedOption(Selected);
	ApplyChoiceStyle(*Combo);
	Combo->OnGenerateWidgetEvent.BindDynamic(this, &UAudienceSamplePanel::GenerateChoiceRow);
	Parent.AddChild(Combo);
	return Combo;
}

UWidget* UAudienceSamplePanel::GenerateChoiceRow(FString Item)
{
	return MakeText(Item, FieldFontSize, InkColor, nullptr, false);
}

UVerticalBox* UAudienceSamplePanel::MakeSection(UPanelWidget& Parent, const FString& Title)
{
	UExpandableArea* Area = WidgetTree->ConstructWidget<UExpandableArea>(UExpandableArea::StaticClass(), NAME_None);
	FExpandableAreaStyle Style = Area->GetStyle();
	Style.CollapsedImage.TintColor = FSlateColor(DimColor);
	Style.ExpandedImage.TintColor = FSlateColor(DimColor);
	Area->SetStyle(Style);
	Area->SetBorderBrush(FieldBrush(TabColor));
	Area->SetHeaderPadding(FieldPadding);
	Area->SetAreaPadding(FMargin(8.f, 0.f, 8.f, 8.f));

	UVerticalBox* Body = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), NAME_None);
	Area->SetContentForSlot(FName(TEXT("Header")), MakeText(Title, 11, InkColor, nullptr, false));
	Area->SetContentForSlot(FName(TEXT("Body")), Body);
	Area->SetIsExpanded(false);
	Pad(Parent.AddChild(Area), FMargin(0.f, 4.f, 0.f, 4.f));
	return Body;
}

UVerticalBox* UAudienceSamplePanel::MakeTab(const TCHAR* PanelName)
{
	UWidgetSwitcher* Switcher = FindNamed<UWidgetSwitcher>(Names::TabSwitcher);
	UVerticalBox* Content = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), FName(PanelName));
	Switcher->AddChild(Content);
	return Content;
}

void UAudienceSamplePanel::ShowTab(int32 Index)
{
	if (UWidgetSwitcher* Switcher = FindNamed<UWidgetSwitcher>(Names::TabSwitcher))
	{
		Switcher->SetActiveWidgetIndex(Index);
	}
}

void UAudienceSamplePanel::BuildUi()
{
	UBorder* Background = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), NAME_None);
	Background->SetBrushColor(PageColor);
	Background->SetPadding(FMargin(12.f));
	WidgetTree->RootWidget = Background;

	UVerticalBox* Page = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), NAME_None);
	Background->SetContent(Page);

	BuildStatusBar(*Page);

	UHorizontalBox* Body = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), NAME_None);
	Page->AddChildToVerticalBox(Body)->SetSize(Fill(1.f));

	// Controls on the left, the log on the right.
	UScrollBox* Controls = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), NAME_None);
	UHorizontalBoxSlot* ControlsSlot = Body->AddChildToHorizontalBox(Controls);
	ControlsSlot->SetSize(Fill(0.52f));
	ControlsSlot->SetPadding(FMargin(0.f, 0.f, 12.f, 0.f));

	UWrapBox* TabBar = MakeRow(*Controls);
	UWidgetSwitcher* Switcher = WidgetTree->ConstructWidget<UWidgetSwitcher>(UWidgetSwitcher::StaticClass(), FName(Names::TabSwitcher));
	Pad(Controls->AddChild(Switcher), FMargin(0.f, 8.f, 0.f, 0.f));

	struct FTabSpec
	{
		const TCHAR* TabName;
		const TCHAR* PanelName;
		const TCHAR* Label;
	};
	const FTabSpec Tabs[] = {
		{ Names::TabSetup, Names::PanelSetup, TEXT("SETUP") },
		{ Names::TabConsent, Names::PanelConsent, TEXT("CONSENT") },
		{ Names::TabTypedEvents, Names::PanelTypedEvents, TEXT("EVENTS") },
		{ Names::TabIdentity, Names::PanelIdentity, TEXT("IDENTITY") },
		{ Names::TabUnreal, Names::PanelUnreal, TEXT("UNREAL") },
	};
	TArray<UVerticalBox*> Panels;
	for (int32 Index = 0; Index < static_cast<int32>(UE_ARRAY_COUNT(Tabs)); ++Index)
	{
		UButton* TabButton = MakeButton(*TabBar, Tabs[Index].Label, Tabs[Index].TabName, [this, Index]() { ShowTab(Index); });
		TabButton->SetBackgroundColor(TabColor);
		Panels.Add(MakeTab(Tabs[Index].PanelName));
	}
	BuildSetupTab(*Panels[0]);
	BuildConsentTab(*Panels[1]);
	BuildEventsTab(*Panels[2]);
	BuildIdentityTab(*Panels[3]);
	BuildUnrealTab(*Panels[4]);

	UVerticalBox* LogColumn = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), NAME_None);
	Body->AddChildToHorizontalBox(LogColumn)->SetSize(Fill(0.48f));
	BuildLogColumn(*LogColumn);
}

void UAudienceSamplePanel::BuildStatusBar(UVerticalBox& Page)
{
	UBorder* Bar = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), NAME_None);
	Bar->SetBrushColor(CardColor);
	Bar->SetPadding(FMargin(12.f, 8.f));
	Page.AddChildToVerticalBox(Bar)->SetPadding(FMargin(0.f, 0.f, 0.f, 10.f));

	UVerticalBox* Inner = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), NAME_None);
	Bar->SetContent(Inner);

	UHorizontalBox* TitleRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), NAME_None);
	Inner->AddChildToVerticalBox(TitleRow);
	TitleRow->AddChildToHorizontalBox(MakeText(TEXT("Immutable Audience SDK, Unreal sample"), 14, InkColor, nullptr, false))->SetSize(Fill(1.f));
	UCheckBox* PathCheck = WidgetTree->ConstructWidget<UCheckBox>(UCheckBox::StaticClass(), FName(Names::UseBlueprintPath));
	TitleRow->AddChildToHorizontalBox(PathCheck)->SetVerticalAlignment(VAlign_Center);
	UHorizontalBoxSlot* PathLabel = TitleRow->AddChildToHorizontalBox(MakeText(TEXT("Call through the Blueprint path (reflection)"), 11, InkColor, nullptr, false));
	PathLabel->SetPadding(FMargin(8.f, 0.f, 0.f, 0.f));
	PathLabel->SetVerticalAlignment(VAlign_Center);

	UWrapBox* Cells = WidgetTree->ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), NAME_None);
	Cells->SetInnerSlotPadding(FVector2D(24.0, 4.0));
	Inner->AddChildToVerticalBox(Cells)->SetPadding(FMargin(0.f, 6.f, 0.f, 0.f));

	struct FCell
	{
		const TCHAR* Label;
		const TCHAR* Name;
	};
	const FCell StatusCells[] = {
		{ TEXT("INITIALISED"), Names::StatusInitialized },
		{ TEXT("ENDPOINT"), Names::StatusEndpoint },
		{ TEXT("CONSENT"), Names::StatusConsent },
		{ TEXT("USER ID"), Names::StatusUser },
		{ TEXT("SESSION ID"), Names::StatusSession },
		{ TEXT("QUEUE"), Names::StatusQueue },
	};
	for (const FCell& Cell : StatusCells)
	{
		UVerticalBox* Box = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), NAME_None);
		Box->AddChildToVerticalBox(MakeText(Cell.Label, 9, DimColor, nullptr, false));
		Box->AddChildToVerticalBox(MakeText(Names::StatusEmptyText, 11, InkColor, Cell.Name, false));
		Cells->AddChildToWrapBox(Box);
	}
}

void UAudienceSamplePanel::BuildSetupTab(UVerticalBox& Tab)
{
	MakeField(Tab, TEXT("PUBLISHABLE KEY"), Names::PublishableKey, TEXT("pk_imapik-yourkey"), TEXT(""));
	MakeChoice(Tab, TEXT("INITIAL CONSENT"), Names::InitialConsent, { TEXT("none"), TEXT("anonymous"), TEXT("full") }, TEXT("anonymous"));
	MakeField(Tab, TEXT("BASE URL OVERRIDE"), Names::BaseUrl, TEXT("(empty: production)"), TEXT(""));
	MakeNote(Tab, TEXT("Read when Init runs. A saved consent choice wins over the initial consent."));

	MakeHeading(Tab, TEXT("ADVANCED"));
	MakeToggle(Tab, TEXT("DEBUG: show the SDK's log lines in the log pane"), Names::Debug, true);
	MakeToggle(Tab, TEXT("TEST MODE: tag every event as a test event"), Names::TestMode, true);
	MakeField(Tab, TEXT("FLUSH INTERVAL (SECONDS)"), Names::FlushInterval, TEXT("5"), TEXT(""));
	MakeField(Tab, TEXT("FLUSH SIZE"), Names::FlushSize, TEXT("20"), TEXT(""));

	MakeHeading(Tab, TEXT("AUTOCAPTURE"));
	MakeToggle(Tab, TEXT("Level events: scene_loaded and scene_unloaded"), Names::AutocaptureScenes, true);
	MakeToggle(Tab, TEXT("First launch"), Names::AutocaptureFirstLaunch, true);
	MakeToggle(Tab, TEXT("App updated"), Names::AutocaptureAppUpdated, true);
	MakeToggle(Tab, TEXT("Button clicks: sends the name of every button pressed, this sample's included"), Names::AutocaptureButtonClicks, false);

	MakeHeading(Tab, TEXT("INIT AND TEARDOWN"));
	UWrapBox* Row = MakeRow(Tab);
	MakeButton(*Row, TEXT("Init"), Names::BtnInit, [this]() { OnInit(false); });
	MakeButton(*Row, TEXT("Flush"), Names::BtnFlush, [this]() { OnFlush(); });
	MakeButton(*Row, TEXT("Reset"), Names::BtnReset, [this]() { OnReset(); });
	MakeButton(*Row, TEXT("Shutdown"), Names::BtnShutdown, [this]() { OnShutdown(); });
	MakeNote(Tab, TEXT("Flush waits for the send and logs how it ended. Shutdown saves unsent events to disk; Init starts the SDK again."));
}

void UAudienceSamplePanel::BuildConsentTab(UVerticalBox& Tab)
{
	UWrapBox* Row = MakeRow(Tab);
	MakeButton(*Row, TEXT("None"), Names::BtnConsentNone, [this]() { OnConsent(EImmutableConsentLevel::None); });
	MakeButton(*Row, TEXT("Anonymous"), Names::BtnConsentAnon, [this]() { OnConsent(EImmutableConsentLevel::Anonymous); });
	MakeButton(*Row, TEXT("Full"), Names::BtnConsentFull, [this]() { OnConsent(EImmutableConsentLevel::Full); });
	MakeNote(Tab, TEXT("None: nothing is sent and the anonymous id is deleted. Anonymous: events carry an anonymous id. Full: also a known user id, so Identify and Alias work."));
	MakeNote(Tab, TEXT("Every change is also sent to the consent endpoint. If that fails it is kept and sent again at the next Init."));
}

void UAudienceSamplePanel::BuildEventsTab(UVerticalBox& Tab)
{
	const TArray<FAudienceEventSpec>& Catalogue = GetAudienceEventCatalogue();
	for (int32 SpecIndex = 0; SpecIndex < Catalogue.Num(); ++SpecIndex)
	{
		const FAudienceEventSpec& Spec = Catalogue[SpecIndex];
		UVerticalBox& Section = *MakeSection(Tab, Spec.Name.ToUpper());
		for (const FAudienceEventField& Field : Spec.Fields)
		{
			const FName FieldName = Names::TypedEventField(Spec.Name, Field.Key);
			const FString Label = Field.Key + (Field.bOptional ? TEXT(" (optional)") : TEXT(""));
			const FString NameText = FieldName.ToString();
			if (Field.Kind == EAudienceFieldKind::Choice)
			{
				MakeChoice(Section, Label, *NameText, Field.Choices, Field.Default);
			}
			else
			{
				MakeField(Section, Label, *NameText, TEXT(""), Field.Default);
			}
		}
		UWrapBox* Row = MakeRow(Section);
		MakeButton(*Row, TEXT("Send ") + Spec.Name, Spec.ButtonName, [this, SpecIndex]() { OnSendEvent(SpecIndex); });
	}

	UVerticalBox& Custom = *MakeSection(Tab, TEXT("CUSTOM EVENT"));
	MakeField(Custom, TEXT("EVENT NAME"), Names::CustomEventName, TEXT("my_custom_event"), TEXT("my_custom_event"));
	MakeField(Custom, TEXT("PROPERTIES (JSON OBJECT)"), Names::CustomEventProps, TEXT("{\"level\":3,\"won\":true}"), TEXT("{\"level\":3,\"won\":true}"));
	MakeButton(*MakeRow(Custom), TEXT("Send custom event"), Names::BtnCustomEvent, [this]() { OnCustomEvent(false); });
	MakeNote(Custom, TEXT("Sent with TrackJson, so numbers and booleans keep their type."));
}

void UAudienceSamplePanel::BuildIdentityTab(UVerticalBox& Tab)
{
	MakeHeading(Tab, TEXT("IDENTITY STATE"));
	struct FState
	{
		const TCHAR* Label;
		const TCHAR* Name;
	};
	const FState States[] = {
		{ TEXT("USER ID"), Names::IdentityUserId },
		{ TEXT("IDENTITY TYPE"), Names::IdentityIdentityType },
		{ TEXT("TRAITS"), Names::IdentityTraitsState },
		{ TEXT("ALIASES"), Names::IdentityAliases },
	};
	for (const FState& State : States)
	{
		UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), NAME_None);
		UHorizontalBoxSlot* LabelSlot = Row->AddChildToHorizontalBox(MakeText(State.Label, 10, DimColor, nullptr, false));
		LabelSlot->SetSize(Fill(0.3f));
		Row->AddChildToHorizontalBox(MakeText(Names::StatusEmptyText, 11, InkColor, State.Name, true))->SetSize(Fill(0.7f));
		Pad(Tab.AddChild(Row), FMargin(0.f, 2.f, 0.f, 2.f));
	}

	const TArray<FString> IdentityTypes = { TEXT("passport"), TEXT("steam"), TEXT("epic"), TEXT("google"), TEXT("apple"), TEXT("discord"), TEXT("email"), TEXT("custom") };

	MakeHeading(Tab, TEXT("IDENTIFY"));
	MakeField(Tab, TEXT("ID"), Names::IdentityId, TEXT("player_12345"), TEXT("sample_player_1"));
	MakeChoice(Tab, TEXT("IDENTITY TYPE"), Names::IdentityType, IdentityTypes, TEXT("custom"));
	MakeField(Tab, TEXT("TRAITS (JSON OBJECT, OPTIONAL)"), Names::IdentityTraits, TEXT("{\"name\":\"Jane\",\"plan\":\"pro\"}"), TEXT("{\"plan\":\"pro\"}"));
	MakeButton(*MakeRow(Tab), TEXT("Identify user"), Names::BtnIdentify, [this]() { OnIdentify(); });

	MakeHeading(Tab, TEXT("UPDATE TRAITS"));
	MakeField(Tab, TEXT("TRAITS (JSON OBJECT)"), Names::TraitsUpdate, TEXT("{\"plan\":\"pro\",\"region\":\"AU\"}"), TEXT("{\"region\":\"AU\"}"));
	MakeButton(*MakeRow(Tab), TEXT("Update traits only"), Names::BtnIdentifyTraits, [this]() { OnIdentifyTraits(); });

	MakeHeading(Tab, TEXT("ALIAS"));
	MakeField(Tab, TEXT("FROM ID"), Names::AliasFromId, TEXT(""), TEXT("guest_1"));
	MakeChoice(Tab, TEXT("FROM TYPE"), Names::AliasFromType, IdentityTypes, TEXT("custom"));
	MakeField(Tab, TEXT("TO ID"), Names::AliasToId, TEXT(""), TEXT("sample_player_1"));
	MakeChoice(Tab, TEXT("TO TYPE"), Names::AliasToType, IdentityTypes, TEXT("custom"));
	MakeButton(*MakeRow(Tab), TEXT("Link identities"), Names::BtnAlias, [this]() { OnAlias(); });
	MakeNote(Tab, TEXT("Identify and Alias need Full consent. Below that the SDK ignores them."));
}

void UAudienceSamplePanel::BuildUnrealTab(UVerticalBox& Tab)
{
	MakeNote(Tab, TEXT("Tick the box in the top bar to send every button through the Blueprint path: the function is found by name and called the way a Blueprint node calls it. Untick it for plain C++ calls."));

	MakeHeading(Tab, TEXT("START AND SEND"));
	UWrapBox* Row = MakeRow(Tab);
	MakeButton(*Row, TEXT("Init from Project Settings"), Names::BtnInitSettings, [this]() { OnInit(true); });
	MakeButton(*Row, TEXT("Flush (no result)"), Names::BtnFlushNoWait, [this]() { OnFlushNoWait(); });
	MakeNote(Tab, TEXT("Init from Project Settings calls Init() with no arguments. The sample copies the key and consent from the Setup tab into the settings first."));

	MakeHeading(Tab, TEXT("CUSTOM EVENT WITH A STRING MAP"));
	MakeButton(*MakeRow(Tab), TEXT("Send (Track, string map)"), Names::BtnCustomEventMap, [this]() { OnCustomEvent(true); });
	MakeNote(Tab, TEXT("Use Track from a Blueprint, where every value is text. It sends the name and properties from the Custom event section of the Events tab."));

	MakeHeading(Tab, TEXT("STATE"));
	UWrapBox* StateRow = MakeRow(Tab);
	MakeButton(*StateRow, TEXT("GetStatus"), Names::BtnGetStatus, [this]() { OnGetStatus(); });
	MakeButton(*StateRow, TEXT("EraseAndStop (delete my data)"), Names::BtnEraseAndStop, [this]() { OnEraseAndStop(); });

	MakeHeading(Tab, TEXT("DEEP LINK"));
	MakeField(Tab, TEXT("URL"), Names::DeepLinkUrl, TEXT(""), TEXT("mygame://open?utm_source=sample&utm_medium=test&utm_campaign=launch"));
	MakeButton(*MakeRow(Tab), TEXT("HandleDeepLink"), Names::BtnDeepLink, [this]() { OnDeepLink(); });
	MakeNote(Tab, TEXT("Only the allow-listed campaign parameters are sent, never the URL."));

	MakeHeading(Tab, TEXT("OFFLINE"));
	UWrapBox* OfflineRow = MakeRow(Tab);
	MakeButton(*OfflineRow, TEXT("Point at a bad URL"), Names::BtnBadUrl, [this]() { OnPointAtUrl(true); });
	MakeButton(*OfflineRow, TEXT("Point back at the real URL"), Names::BtnRestoreUrl, [this]() { OnPointAtUrl(false); });
	MakeNote(Tab, TEXT("The SDK reads its address at Init, so each button does Shutdown then Init. Send events and change consent while it is pointed at the bad URL: sends fail and are retried, and the consent change is kept. Point back and Init sends them."));
}

void UAudienceSamplePanel::BuildLogColumn(UVerticalBox& Column)
{
	UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), NAME_None);
	Column.AddChildToVerticalBox(Header)->SetPadding(FMargin(0.f, 0.f, 0.f, 6.f));
	Header->AddChildToHorizontalBox(MakeText(TEXT("EVENT LOG"), 12, InkColor, nullptr, false));
	Header->AddChildToHorizontalBox(MakeText(TEXT("0"), 11, DimColor, Names::LogCount, false))->SetPadding(FMargin(8.f, 0.f, 0.f, 0.f));
	UHorizontalBoxSlot* Spacer = Header->AddChildToHorizontalBox(MakeText(TEXT(""), 11, DimColor, nullptr, false));
	Spacer->SetSize(Fill(1.f));

	UWrapBox* Buttons = WidgetTree->ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), NAME_None);
	Buttons->SetInnerSlotPadding(FVector2D(6.0, 0.0));
	Header->AddChildToHorizontalBox(Buttons);
	MakeButton(*Buttons, TEXT("Copy"), Names::BtnCopyLog, [this]() { OnCopyLog(); });
	MakeButton(*Buttons, TEXT("Clear"), Names::BtnClearLog, [this]() { OnClearLog(); });

	UBorder* Frame = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), NAME_None);
	Frame->SetBrushColor(CardColor);
	Frame->SetPadding(FMargin(8.f));
	Column.AddChildToVerticalBox(Frame)->SetSize(Fill(1.f));

	UScrollBox* Log = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), FName(Names::Log));
	Frame->SetContent(Log);
}

// reading the controls

FString UAudienceSamplePanel::TextOf(const TCHAR* Name) const
{
	const UEditableTextBox* Box = FindNamed<UEditableTextBox>(Name);
	return Box ? Box->GetText().ToString().TrimStartAndEnd() : FString();
}

void UAudienceSamplePanel::SetTextOf(const TCHAR* Name, const FString& Value)
{
	if (UEditableTextBox* Box = FindNamed<UEditableTextBox>(Name))
	{
		Box->SetText(FText::FromString(Value));
	}
}

bool UAudienceSamplePanel::IsChecked(const TCHAR* Name) const
{
	const UCheckBox* Check = FindNamed<UCheckBox>(Name);
	return Check && Check->IsChecked();
}

FString UAudienceSamplePanel::ChoiceOf(const TCHAR* Name) const
{
	const UComboBoxString* Combo = FindNamed<UComboBoxString>(Name);
	return Combo ? Combo->GetSelectedOption() : FString();
}
