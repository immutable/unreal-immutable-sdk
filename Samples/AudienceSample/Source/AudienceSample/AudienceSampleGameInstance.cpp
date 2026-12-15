#include "AudienceSampleGameInstance.h"

#include "AudienceSampleE2E.h"
#include "AudienceSamplePanel.h"

#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

void UAudienceSampleGameInstance::Init()
{
	// Super first: it creates the subsystems, the Audience one included.
	Super::Init();
	Options = FAudienceSampleOptions::Load();
	if (FParse::Param(FCommandLine::Get(), TEXT("AudienceE2E")))
	{
		E2E = NewObject<UAudienceSampleE2E>(this);
		E2E->Start(*this, Options);
		return;
	}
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
