#pragma once

#include "CoreMinimal.h"
#include "ImmutableAudienceCore/Types.h"
#include "ImmutableAudienceSettings.h"

namespace ImmutableAudience
{
inline imtbl::audience::AutocaptureGroupConfig ToGroupConfig(bool bEnabled, int32 MaxPerSession, double SampleRate)
{
	imtbl::audience::AutocaptureGroupConfig Out;
	Out.enabled = bEnabled;
	Out.max_events_per_session = MaxPerSession;
	Out.session_sample_rate = SampleRate;
	return Out;
}

/** The four groups of automatic events as Project Settings set them. */
inline imtbl::audience::AutocaptureConfig AutocaptureFromSettings(const UImmutableAudienceSettings& Settings)
{
	imtbl::audience::AutocaptureConfig Out;
	Out.first_launch = ToGroupConfig(Settings.bTrackFirstLaunch, Settings.FirstLaunchMaxPerSession, Settings.FirstLaunchSampleRate);
	Out.app_updated = ToGroupConfig(Settings.bTrackAppUpdated, Settings.AppUpdatedMaxPerSession, Settings.AppUpdatedSampleRate);
	Out.scenes = ToGroupConfig(Settings.bTrackLevelEvents, Settings.LevelEventsMaxPerSession, Settings.LevelEventsSampleRate);
	Out.button_clicks = ToGroupConfig(Settings.bTrackButtonClicks, Settings.ButtonClicksMaxPerSession, Settings.ButtonClicksSampleRate);
	return Out;
}

/** Editor and Play In Editor sessions are always test traffic, so they never reach production dashboards. */
inline bool IsTestTraffic(bool bTestModeSetting, bool bRunningInEditor)
{
	return bTestModeSetting || bRunningInEditor;
}
} // namespace ImmutableAudience
