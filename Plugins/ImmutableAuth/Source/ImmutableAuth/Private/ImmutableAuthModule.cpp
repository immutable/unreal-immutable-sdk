#include "ImmutableAuthModule.h"

#include "DesktopRedirect.h"
#include "CoreGlobals.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "ImmutableAuthSettings.h"

void FImmutableAuthModule::StartupModule()
{
#if !PLATFORM_ANDROID && !PLATFORM_APPLE
	// Only for a redirect URI from the settings: a game that calls Configure at runtime gets the same check there.
	const UImmutableAuthSettings* Settings = GetDefault<UImmutableAuthSettings>();
	if (!IsRunningCommandlet() && !GIsEditor && ImmutableAuthPlatform::SpoolLaunchRedirect(Settings->RedirectUri))
	{
		FPlatformMisc::RequestExit(true);
	}
#endif
}

IMPLEMENT_MODULE(FImmutableAuthModule, ImmutableAuth)
