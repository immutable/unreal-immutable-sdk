#pragma once

#include "CoreMinimal.h"
#include "AudienceSampleOptions.h"
#include "Containers/Ticker.h"
#include "Engine/GameInstance.h"
#include "ImmutableAudienceTypes.h"
#include "UObject/Object.h"
#include "AudienceSampleE2E.generated.h"

class UImmutableAudienceSubsystem;

/**
 * -AudienceE2E: the unattended run CI uses. Instead of the panel it makes every Audience call once through the C++ path
 * and once through the Blueprint path, flushes to the backend, prints one AUDIENCE_E2E line per step and a summary,
 * then ends the process with exit code 0 only if every step passed. Needs a publishable key from a test project and nothing on screen.
 */
UCLASS()
class AUDIENCESAMPLE_API UAudienceSampleE2E : public UObject
{
	GENERATED_BODY()

public:
	void Start(UGameInstance& InGameInstance, const FAudienceSampleOptions& InOptions);

	virtual void BeginDestroy() override;

	UFUNCTION()
	void HandleFlushComplete(bool bSuccess, const FString& Error);

	UFUNCTION()
	void HandleSdkError(EImmutableAudienceErrorCode Code, const FString& Message);

private:
	bool WaitForWorld(float DeltaTime);
	bool StartBlueprintPass(float DeltaTime);
	bool CheckDeadline(float DeltaTime);
	bool CheckConfig();
	void RunPass(bool bBlueprint);
	void Step(const FString& Name, bool bOk, const FString& Detail);
	void Finish();
	UImmutableAudienceSubsystem* GetSdk() const;

	TWeakObjectPtr<UGameInstance> GameInstance;
	FAudienceSampleOptions Options;
	FTSTicker::FDelegateHandle StartHandle;
	FTSTicker::FDelegateHandle DeadlineHandle;
	FString StepPrefix;
	FString RunStamp;
	double Deadline = 0.0;
	int32 StepCount = 0;
	int32 FailCount = 0;
	int32 SdkErrors = 0;
	bool bBlueprintPass = false;
	bool bFinished = false;
};
