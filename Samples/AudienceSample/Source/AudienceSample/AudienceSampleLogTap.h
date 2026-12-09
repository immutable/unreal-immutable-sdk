#pragma once

#include "CoreMinimal.h"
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

	void SetCaptureHttp(bool bCapture) { bCaptureHttp = bCapture; }
	void Drain(TArray<FLine>& Out);

	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override;

private:
	TArray<FLine> Lines;
	bool bCaptureHttp = false;
};
