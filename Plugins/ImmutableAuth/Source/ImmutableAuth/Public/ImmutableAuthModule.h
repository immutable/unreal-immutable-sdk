#pragma once

#include "Modules/ModuleManager.h"

class FImmutableAuthModule : public IModuleInterface
{
public:
	/** Windows and Linux: a second launch by the OS protocol handler hands its redirect to the running game and exits. */
	virtual void StartupModule() override;
};
