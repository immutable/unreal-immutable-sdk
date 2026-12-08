#include "ButtonClickCapture.h"

#include "Blueprint/UserWidget.h"
#include "Components/Button.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Layout/WidgetPath.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SWidget.h"

namespace ImmutableAudience
{
namespace
{
// Buttons are found by their Slate widget, not by the name tag UMG puts on it: Shipping builds leave that tag out.

/** The UMG button deepest in Path, or null. Slate leaves a disabled widget and everything under it out of a path. */
UButton* ButtonInPath(const FWidgetPath& Path)
{
	TMap<const SWidget*, int32> Depth;
	for (int32 Index = 0; Index < Path.Widgets.Num(); ++Index)
	{
		Depth.Add(&Path.Widgets[Index].Widget.Get(), Index);
	}
	UButton* Found = nullptr;
	int32 FoundDepth = -1;
	for (TObjectIterator<UButton> It; It; ++It)
	{
		const TSharedPtr<SWidget> Cached = It->GetCachedWidget();
		const int32* Index = Cached.IsValid() ? Depth.Find(Cached.Get()) : nullptr;
		if (Index && *Index > FoundDepth)
		{
			Found = *It;
			FoundDepth = *Index;
		}
	}
	return Found;
}

UButton* ButtonUnderCursor(FSlateApplication& SlateApp, const FPointerEvent& Event)
{
	return ButtonInPath(SlateApp.LocateWindowUnderMouse(Event.GetScreenSpacePosition(), SlateApp.GetInteractiveTopLevelWindows()));
}

UButton* FocusedButton(FSlateApplication& SlateApp, const FKeyEvent& Event)
{
	const TSharedPtr<SWidget> Focused = SlateApp.GetUserFocusedWidget(Event.GetUserIndex());
	if (!Focused.IsValid() || !Focused->IsEnabled())
	{
		return nullptr;
	}
	// A CommonUI button hands out a box around the widget that takes focus, so the one above it counts too.
	const TSharedPtr<SWidget> Parent = Focused->GetParentWidget();
	UButton* ParentMatch = nullptr;
	for (TObjectIterator<UButton> It; It; ++It)
	{
		const TSharedPtr<SWidget> Cached = It->GetCachedWidget();
		if (Cached == Focused)
		{
			return *It;
		}
		if (Parent.IsValid() && Cached == Parent)
		{
			ParentMatch = *It;
		}
	}
	return ParentMatch;
}

/** The name the game gave the button. */
FString ElementName(const UButton& Button)
{
	// CommonUI builds a hidden UButton inside each of its buttons: the game's name is on the button around it.
	if (Button.GetClass()->GetName().StartsWith(TEXT("CommonButtonInternal")))
	{
		if (const UUserWidget* Owner = Button.GetTypedOuter<UUserWidget>())
		{
			return Owner->GetName();
		}
	}
	return Button.GetName();
}

class FButtonInputProcessor final : public IInputProcessor
{
public:
	explicit FButtonInputProcessor(TFunction<void(const FString&, const UWorld*)> InOnClick) : OnClick(MoveTemp(InOnClick)) {}

	virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}

	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override
	{
		PressMouse(SlateApp, Event);
		return false;
	}

	// The second press of a double click is a click on its own.
	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override
	{
		PressMouse(SlateApp, Event);
		return false;
	}

	virtual bool HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override
	{
		if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			UButton* Down = MousePressed.Get();
			MousePressed.Reset();
			if (Down && Down == ButtonUnderCursor(SlateApp, Event))
			{
				Report(*Down);
			}
		}
		return false;
	}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& Event) override
	{
		if (!Event.IsRepeat() && SlateApp.GetNavigationActionFromKey(Event) == EUINavigationAction::Accept)
		{
			KeyPressed = FocusedButton(SlateApp, Event);
		}
		return false;
	}

	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& Event) override
	{
		if (SlateApp.GetNavigationActionFromKey(Event) == EUINavigationAction::Accept)
		{
			UButton* Down = KeyPressed.Get();
			KeyPressed.Reset();
			if (Down && Down == FocusedButton(SlateApp, Event))
			{
				Report(*Down);
			}
		}
		return false;
	}

private:
	void PressMouse(FSlateApplication& SlateApp, const FPointerEvent& Event)
	{
		if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			MousePressed = ButtonUnderCursor(SlateApp, Event);
		}
	}

	void Report(const UButton& Button) const
	{
		OnClick(ElementName(Button), Button.GetWorld());
	}

	TFunction<void(const FString&, const UWorld*)> OnClick;
	TWeakObjectPtr<UButton> MousePressed;
	TWeakObjectPtr<UButton> KeyPressed;
};
} // namespace

void FButtonClickCapture::Start(TFunction<void(const FString& ElementId, const UWorld* World)> OnClick)
{
	if (Processor.IsValid() || !FSlateApplication::IsInitialized())
	{
		return;
	}
	Processor = MakeShared<FButtonInputProcessor>(MoveTemp(OnClick));
	FSlateApplication::Get().RegisterInputPreProcessor(Processor);
}

void FButtonClickCapture::Stop()
{
	if (Processor.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(Processor);
	}
	Processor.Reset();
}
} // namespace ImmutableAudience
