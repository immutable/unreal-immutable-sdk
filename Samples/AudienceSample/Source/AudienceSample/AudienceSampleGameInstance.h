#pragma once

#include "CoreMinimal.h"
#include "AudienceSampleOptions.h"
#include "Containers/Ticker.h"
#include "Engine/GameInstance.h"
#include "AudienceSampleGameInstance.generated.h"

class UAudienceSamplePanel;

/**
 * Opens the sample's screen. Set as the project's game instance in Config/DefaultEngine.ini, so no map or widget asset
 * is needed: the panel is created as soon as the first player controller exists and added to the viewport.
 */
UCLASS()
class AUDIENCESAMPLE_API UAudienceSampleGameInstance : public UGameInstance
{
	GENERATED_BODY()

public:
	virtual void Init() override;
	virtual void Shutdown() override;

	/** Null until the screen is open. Tests find the buttons through its WidgetTree. */
	UAudienceSamplePanel* GetPanel() const { return Panel; }

private:
	bool TryOpenPanel(float DeltaTime);

	UPROPERTY()
	TObjectPtr<UAudienceSamplePanel> Panel;

	FAudienceSampleOptions Options;
	FTSTicker::FDelegateHandle OpenHandle;
};
