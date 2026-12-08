#pragma once

#include "CoreMinimal.h"

class IInputProcessor;
class UWorld;

namespace ImmutableAudience
{
/**
 * Watches mouse, keyboard and gamepad input for clicks on UMG buttons and reports each button's name and world. A click
 * is a press and a release on the same button, as Slate counts it. Reads input only: it never handles an event, so the
 * game sees everything as before.
 */
class FButtonClickCapture
{
public:
	~FButtonClickCapture() { Stop(); }

	/** No-op if already running or Slate is not up. */
	void Start(TFunction<void(const FString& ElementId, const UWorld* World)> OnClick);
	void Stop();

private:
	TSharedPtr<IInputProcessor> Processor;
};
} // namespace ImmutableAudience
