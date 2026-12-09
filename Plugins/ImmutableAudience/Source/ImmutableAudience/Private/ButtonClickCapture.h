#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/StrongObjectPtr.h"
#include "ButtonClickCapture.generated.h"

class UButton;
class UWorld;

/** A dynamic delegate carries no sender, so each button the capture listens to gets its own relay. */
UCLASS(Transient)
class UImmutableAudienceButtonRelay : public UObject
{
	GENERATED_BODY()

public:
	TWeakObjectPtr<UButton> Button;
	TFunction<void(const UButton&)> Report;

	UFUNCTION()
	void HandleClicked();
};

namespace ImmutableAudience
{
/**
 * Reports each click on a UMG button by listening to the button's own OnClicked event. Slate decides what a click is for
 * every input (mouse, finger tap, keyboard, gamepad), so one press is one click however it arrived. Menus are created while
 * the game runs, so buttons are found by a periodic scan, not once at start.
 */
class FButtonClickCapture final
{
public:
	using FOnClick = TFunction<void(const FString& ElementId, const UWorld* World)>;

	~FButtonClickCapture() { Stop(); }

	/** No-op if already running. */
	void Start(FOnClick InOnClick);
	void Stop();

	/** Call every frame while running: scans a few times a second. */
	void Tick(float DeltaTime);

	/** Listens to every button on screen that is not listened to yet. */
	void Scan();

private:
	FOnClick OnClick;
	TMap<TWeakObjectPtr<UButton>, TStrongObjectPtr<UImmutableAudienceButtonRelay>> Relays;
	float SecondsSinceScan = 0.f;
};
} // namespace ImmutableAudience
