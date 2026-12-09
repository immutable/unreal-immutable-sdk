#include "AudienceSampleGameInstance.h"

#include "AudienceSamplePanel.h"

#include "GameFramework/PlayerController.h"

void UAudienceSampleGameInstance::Init()
{
	// Super first: it creates the subsystems, the Audience one included.
	Super::Init();
	Options = FAudienceSampleOptions::Load();
	// No world or player exists yet, so try again every tenth of a second until one does.
	OpenHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UAudienceSampleGameInstance::TryOpenPanel), 0.1f);
}

void UAudienceSampleGameInstance::Shutdown()
{
	FTSTicker::GetCoreTicker().RemoveTicker(OpenHandle);
	if (Panel)
	{
		Panel->RestoreSettings();
	}
	Panel = nullptr;
	Super::Shutdown();
}

bool UAudienceSampleGameInstance::TryOpenPanel(float)
{
	if (Panel)
	{
		return false;
	}
	APlayerController* Controller = GetFirstLocalPlayerController(GetWorld());
	if (!Controller)
	{
		return true;
	}
	Panel = CreateWidget<UAudienceSamplePanel>(Controller, UAudienceSamplePanel::StaticClass());
	if (!Panel)
	{
		return false;
	}
	Panel->Setup(this, Options);
	Panel->AddToViewport(10);

	FInputModeUIOnly InputMode;
	InputMode.SetWidgetToFocus(Panel->TakeWidget());
	Controller->SetInputMode(InputMode);
	Controller->SetShowMouseCursor(true);
	return false;
}
