#include "ButtonClickCapture.h"

#include "Blueprint/UserWidget.h"
#include "Components/Button.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

void UImmutableAudienceButtonRelay::HandleClicked()
{
	// A copy: Report may end up shutting the SDK down, which clears it while it runs.
	const TFunction<void(const UButton&)> Notify = Report;
	const UButton* Source = Button.Get();
	if (Source && Notify)
	{
		Notify(*Source);
	}
}

namespace ImmutableAudience
{
namespace
{
// A button tapped within this long of its widget being built is missed.
constexpr float ScanIntervalSeconds = 0.1f;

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
} // namespace

void FButtonClickCapture::Start(FOnClick InOnClick)
{
	if (OnClick)
	{
		return;
	}
	OnClick = MoveTemp(InOnClick);
	SecondsSinceScan = 0.f;
	Scan();
}

void FButtonClickCapture::Stop()
{
	for (TPair<TWeakObjectPtr<UButton>, TStrongObjectPtr<UImmutableAudienceButtonRelay>>& Entry : Relays)
	{
		if (UButton* Button = Entry.Key.Get())
		{
			Button->OnClicked.RemoveAll(Entry.Value.Get());
		}
		if (Entry.Value)
		{
			Entry.Value->Report = nullptr;
		}
	}
	Relays.Reset();
	OnClick = nullptr;
}

void FButtonClickCapture::Tick(const float DeltaTime)
{
	SecondsSinceScan += DeltaTime;
	if (SecondsSinceScan >= ScanIntervalSeconds)
	{
		SecondsSinceScan = 0.f;
		Scan();
	}
}

void FButtonClickCapture::Scan()
{
	if (!OnClick)
	{
		return;
	}
	for (auto It = Relays.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}

	TArray<UObject*> Found;
	GetObjectsOfClass(UButton::StaticClass(), Found, true, RF_ClassDefaultObject, EInternalObjectFlags::Garbage);
	for (UObject* Object : Found)
	{
		UButton* Button = static_cast<UButton*>(Object);
		if (!IsValid(Button))
		{
			continue;
		}
		if (const TStrongObjectPtr<UImmutableAudienceButtonRelay>* Existing = Relays.Find(Button))
		{
			// Game code that clears OnClicked drops the listener: put it back.
			Button->OnClicked.AddUniqueDynamic(Existing->Get(), &UImmutableAudienceButtonRelay::HandleClicked);
			continue;
		}
		// A button with no Slate widget cannot be clicked yet, and a template inside a widget blueprint never has one, so
		// a listener is never put on a template that every widget made from it would copy. It is picked up once built.
		if (!Button->GetCachedWidget().IsValid())
		{
			continue;
		}
		// Not owned by the button: a relay inside it would keep the button alive for as long as the capture runs.
		UImmutableAudienceButtonRelay* Relay = NewObject<UImmutableAudienceButtonRelay>(GetTransientPackage());
		Relay->Button = Button;
		Relay->Report = [this](const UButton& Clicked)
		{
			const FOnClick Notify = OnClick;
			if (Notify)
			{
				Notify(ElementName(Clicked), Clicked.GetWorld());
			}
		};
		Button->OnClicked.AddDynamic(Relay, &UImmutableAudienceButtonRelay::HandleClicked);
		Relays.Add(Button, TStrongObjectPtr<UImmutableAudienceButtonRelay>(Relay));
	}
}
} // namespace ImmutableAudience
