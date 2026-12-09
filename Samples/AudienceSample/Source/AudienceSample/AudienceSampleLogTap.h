#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Misc/OutputDevice.h"

/**
 * Copies the SDK's lines out of the engine log so the panel can show them. The SDK writes to LogImmutableAudience, and
 * its HTTP calls go through LogHttp. Shipping builds compile engine logging out, so nothing arrives there.
 */
class FAudienceSampleLogTap : public FOutputDevice
{
public:
	struct FLine
	{
		ELogVerbosity::Type Verbosity = ELogVerbosity::Log;
		FName Category;
		FString Text;
	};

	FAudienceSampleLogTap();
	virtual ~FAudienceSampleLogTap() override;

	void SetCaptureHttp(bool bCapture);
	void Drain(TArray<FLine>& Out);

	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override;

private:
	// The engine log thread writes here and the panel reads on the game thread.
	FCriticalSection Mutex;
	TArray<FLine> Lines;
	bool bCaptureHttp = false;
};
