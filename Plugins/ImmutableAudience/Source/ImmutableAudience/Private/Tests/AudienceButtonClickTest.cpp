// In-engine checks of the button click capture. Each test creates a UMG button and presses it in this process, with no
// window and no phone, then reads what the core client would have sent. The subsystem is not created in the editor, so
// the core client is built here with the same capture wiring.
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include <map>

#include "ButtonClickCapture.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Framework/Application/SlateApplication.h"
#include "ImmutableAudienceCore/Audience.h"
#include "ImmutableAudienceCore/Constants.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealPorts.h"
#include "Widgets/SWidget.h"

using namespace ImmutableAudience;

namespace
{
namespace core = imtbl::audience;

class FMemoryFiles final : public core::IFileStore
{
public:
	bool ReadAll(const std::string& Path, std::string* Out) override
	{
		const auto Found = Files.find(Path);
		if (Found != Files.end())
		{
			*Out = Found->second;
		}
		return Found != Files.end();
	}
	bool WriteAtomic(const std::string& Path, const std::string& Data) override
	{
		Files[Path] = Data;
		return true;
	}
	bool WriteInPlace(const std::string& Path, const std::string& Data) override
	{
		const auto Found = Files.find(Path);
		if (Found == Files.end())
		{
			return false;
		}
		Found->second = Data;
		return true;
	}
	bool Remove(const std::string& Path) override
	{
		Files.erase(Path);
		return true;
	}
	bool Exists(const std::string& Path) override
	{
		const std::string Prefix = Path + "/";
		for (const auto& File : Files)
		{
			if (File.first == Path || File.first.compare(0, Prefix.size(), Prefix) == 0)
			{
				return true;
			}
		}
		return false;
	}
	bool List(const std::string& Dir, std::vector<std::string>* Names) override
	{
		Names->clear();
		const std::string Prefix = Dir + "/";
		for (const auto& File : Files)
		{
			if (File.first.compare(0, Prefix.size(), Prefix) == 0 && File.first.find('/', Prefix.size()) == std::string::npos)
			{
				Names->push_back(File.first.substr(Prefix.size()));
			}
		}
		return true;
	}

private:
	std::map<std::string, std::string> Files;
};

class FRecordingHttp final : public core::IHttpClient
{
public:
	void Send(core::HttpRequest Request, std::function<void(core::HttpResponse)> Done) override
	{
		Bodies.Add(Request.method == "POST" ? Request.body : std::string());
		core::HttpResponse Response;
		Response.status = 200;
		Response.body = "{}";
		Done(Response);
	}

	TArray<std::string> Bodies;
};

/** The core client the subsystem owns, with nothing leaving the process, wired to a capture the way StartButtonCapture does. */
struct FRig
{
	FRig()
	{
		core::Config Config;
		Config.publishable_key = "pk_test";
		Config.consent = core::ConsentLevel::kAnonymous;
		Config.autocapture.button_clicks.enabled = true;
		Config.jitter = [] { return 0.5; };
		Client.Init(Config);
		Client.OnSceneLoaded("MainMenu", /*additive*/ false);
		StartCapture();
	}

	~FRig()
	{
		Capture.Stop();
		Client.Shutdown();
	}

	void StartCapture()
	{
		Capture.Start([this](const FString& ElementId, const UWorld*) { Client.OnButtonClicked(ToStd(ElementId)); });
	}

	/** The properties of every button_clicked event sent so far. */
	TArray<FString> Clicks()
	{
		Client.Flush();
		TArray<FString> Out;
		for (const std::string& Body : Http.Bodies)
		{
			core::Value Parsed;
			const core::Value* Messages = core::Value::Parse(Body, &Parsed) ? Parsed.Find("messages") : nullptr;
			if (!Messages || !Messages->AsArray())
			{
				continue;
			}
			for (const core::Value& Message : *Messages->AsArray())
			{
				const core::Value* Name = Message.Find("eventName");
				const core::Value* Properties = Message.Find("properties");
				if (Name && Name->AsString() && *Name->AsString() == "button_clicked" && Properties)
				{
					Out.Add(FromStd(Properties->ToJson()));
				}
			}
		}
		return Out;
	}

	FUnrealClock Clock;
	FUnrealIdGenerator Ids;
	FMemoryFiles Files;
	FRecordingHttp Http;
	core::Client Client{core::Client::Deps{Clock, Ids, Files, Http}};
	FButtonClickCapture Capture;
};

/** Buttons live under their own widget tree, so a name can be reused from one test to the next. */
struct FButtons
{
	FButtons() : Outer(NewObject<UWidgetTree>(GetTransientPackage())) {}

	/** Built, as a button on screen is: the capture only listens to buttons that have a Slate widget. */
	UButton* Make(const TCHAR* Name, const bool bBuilt = true)
	{
		UButton* Button = NewObject<UButton>(Outer.Get(), UButton::StaticClass(), FName(Name));
		// The click the button decides on without Slate's mouse capture, which a call made directly on the widget cannot set up.
		Button->SetClickMethod(EButtonClickMethod::MouseDown);
		Button->SetTouchMethod(EButtonTouchMethod::PreciseTap);
		Buttons.Emplace(Button);
		if (bBuilt)
		{
			Button->TakeWidget();
		}
		return Button;
	}

	TStrongObjectPtr<UWidgetTree> Outer;
	TArray<TStrongObjectPtr<UButton>> Buttons;
};

FGeometry ButtonGeometry()
{
	return FGeometry::MakeRoot(FVector2f(100.f, 100.f), FSlateLayoutTransform());
}

FPointerEvent MouseEvent(const FKey& Button)
{
	const FVector2f At(10.f, 10.f);
	return FPointerEvent(0, At, At, TSet<FKey>({Button}), Button, 0.f, FModifierKeysState());
}

FPointerEvent TouchEvent()
{
	const FVector2f At(10.f, 10.f);
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 8
	return FPointerEvent(0, 0, At, At, 1.f, true, false, false, FModifierKeysState());
#else
	return FPointerEvent(0, 0, At, At, 1.f, true, false, false, FModifierKeysState(), 0);
#endif
}

FKeyEvent KeyEvent(const FKey& Key)
{
	return FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0);
}

void PressWithMouse(UButton& Button)
{
	const TSharedRef<SWidget> Widget = Button.TakeWidget();
	Widget->OnMouseButtonDown(ButtonGeometry(), MouseEvent(EKeys::LeftMouseButton));
	Widget->OnMouseButtonUp(ButtonGeometry(), MouseEvent(EKeys::LeftMouseButton));
}

void PressWithFinger(UButton& Button)
{
	const TSharedRef<SWidget> Widget = Button.TakeWidget();
	Widget->OnMouseButtonDown(ButtonGeometry(), TouchEvent());
	Widget->OnMouseButtonUp(ButtonGeometry(), TouchEvent());
}

void PressWithKey(UButton& Button, const FKey& Key)
{
	const TSharedRef<SWidget> Widget = Button.TakeWidget();
	Widget->OnKeyDown(ButtonGeometry(), KeyEvent(Key));
	Widget->OnKeyUp(ButtonGeometry(), KeyEvent(Key));
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceButtonClickTrackedTest, "Immutable.Audience.ButtonClicks.AClickIsTrackedWithTheSameFields",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceButtonClickTrackedTest::RunTest(const FString&)
{
	FRig Rig;
	FButtons Buttons;
	UButton* Play = Buttons.Make(TEXT("PlayButton"));
	Rig.Capture.Scan();

	Play->OnClicked.Broadcast();

	const TArray<FString> Clicks = Rig.Clicks();
	TestEqual(TEXT("one event"), Clicks.Num(), 1);
	if (Clicks.Num() == 1)
	{
		TestEqual(TEXT("name, type and map"), Clicks[0], FString(TEXT("{\"element_id\":\"PlayButton\",\"element_type\":\"button\",\"scene_name\":\"MainMenu\"}")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceButtonClickInputsTest, "Immutable.Audience.ButtonClicks.MouseFingerKeyboardAndGamepadCountOnceEach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceButtonClickInputsTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Slate is running, which the keyboard and gamepad presses need"), FSlateApplication::IsInitialized()))
	{
		return true;
	}
	FRig Rig;
	FButtons Buttons;
	UButton* Play = Buttons.Make(TEXT("PlayButton"));
	Rig.Capture.Scan();

	PressWithMouse(*Play);
	TestEqual(TEXT("a mouse click"), Rig.Clicks().Num(), 1);
	TestTrue(TEXT("the finger tap is a touch event"), TouchEvent().IsTouchEvent());
	PressWithFinger(*Play);
	TestEqual(TEXT("a finger tap"), Rig.Clicks().Num(), 2);
	PressWithKey(*Play, EKeys::Enter);
	TestEqual(TEXT("the Enter key"), Rig.Clicks().Num(), 3);
	PressWithKey(*Play, EKeys::Gamepad_FaceButton_Bottom);
	TestEqual(TEXT("the gamepad accept button"), Rig.Clicks().Num(), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceButtonClickLateTest, "Immutable.Audience.ButtonClicks.AButtonCreatedAfterStartIsCounted",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceButtonClickLateTest::RunTest(const FString&)
{
	FRig Rig;
	FButtons Buttons;
	UButton* Menu = Buttons.Make(TEXT("OpenedLaterButton"));

	// The subsystem ticks the capture every frame; the scan runs a few times a second.
	Rig.Capture.Tick(0.2f);
	Menu->OnClicked.Broadcast();

	TestEqual(TEXT("counted without a scan call"), Rig.Clicks().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceButtonClickOnceTest, "Immutable.Audience.ButtonClicks.RepeatedScansCountAPressOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceButtonClickOnceTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Slate is running, which a press needs"), FSlateApplication::IsInitialized()))
	{
		return true;
	}
	FRig Rig;
	FButtons Buttons;
	UButton* Play = Buttons.Make(TEXT("PlayButton"));

	// Starting again and scanning again must not stack a second listener on the same button.
	Rig.StartCapture();
	Rig.Capture.Scan();
	Rig.Capture.Scan();
	Rig.Capture.Tick(0.2f);
	PressWithMouse(*Play);
	TestEqual(TEXT("one press, one event"), Rig.Clicks().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceButtonClickStopTest, "Immutable.Audience.ButtonClicks.StopReleasesTheButtonsAndRestartCountsAgain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceButtonClickStopTest::RunTest(const FString&)
{
	FRig Rig;
	FButtons Buttons;
	UButton* Play = Buttons.Make(TEXT("PlayButton"));
	Rig.Capture.Scan();
	Play->OnClicked.Broadcast();
	TestEqual(TEXT("counted while running"), Rig.Clicks().Num(), 1);

	Rig.Capture.Stop();
	TestFalse(TEXT("the button is released"), Play->OnClicked.IsBound());
	Play->OnClicked.Broadcast();
	TestEqual(TEXT("nothing counted while stopped"), Rig.Clicks().Num(), 1);

	Rig.StartCapture();
	Play->OnClicked.Broadcast();
	TestEqual(TEXT("counted again after a restart"), Rig.Clicks().Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceButtonClickNotBuiltTest, "Immutable.Audience.ButtonClicks.AButtonWithNoWidgetIsLeftAloneUntilBuilt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceButtonClickNotBuiltTest::RunTest(const FString&)
{
	FRig Rig;
	FButtons Buttons;
	UButton* NotBuilt = Buttons.Make(TEXT("NotBuiltYet"), /*bBuilt*/ false);

	Rig.Capture.Tick(0.2f);
	TestFalse(TEXT("no widget, not listened to"), NotBuilt->OnClicked.IsBound());

	NotBuilt->TakeWidget();
	Rig.Capture.Tick(0.2f);
	NotBuilt->OnClicked.Broadcast();
	TestEqual(TEXT("listened to once it is built"), Rig.Clicks().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceButtonClickClearedTest, "Immutable.Audience.ButtonClicks.AListenerTheGameClearsIsPutBack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceButtonClickClearedTest::RunTest(const FString&)
{
	FRig Rig;
	FButtons Buttons;
	UButton* Play = Buttons.Make(TEXT("PlayButton"));
	Rig.Capture.Scan();

	Play->OnClicked.Clear();
	Rig.Capture.Tick(0.2f);
	Rig.Capture.Tick(0.2f);
	Play->OnClicked.Broadcast();
	TestEqual(TEXT("one listener again, not two"), Rig.Clicks().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceButtonClickCapTest, "Immutable.Audience.ButtonClicks.StopsAtTheSessionCap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceButtonClickCapTest::RunTest(const FString&)
{
	FRig Rig;
	FButtons Buttons;
	UButton* Play = Buttons.Make(TEXT("PlayButton"));
	Rig.Capture.Scan();

	for (int32 Index = 0; Index < core::kDefaultAutocapturePerSession + 10; ++Index)
	{
		Play->OnClicked.Broadcast();
	}

	TestEqual(TEXT("the default cap"), Rig.Clicks().Num(), core::kDefaultAutocapturePerSession);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
