#pragma once

#include "CoreMinimal.h"

namespace ImmutableAudience
{
/**
 * Hands every link that opened the app to OnUrl, on the game thread:
 *  - a URL on the command line (Windows and Linux protocol handlers, Mac launches), once, at start;
 *  - iOS: FIOSCoreDelegates::OnOpenURL;
 *  - Android: the GameActivity intent, through the UPL when "Capture Deep Links" is on.
 * Only one capture is active at a time; Stop detaches it. Never compiled in an engine.
 */
void StartDeepLinkCapture(TFunction<void(const FString&)> OnUrl);
void StopDeepLinkCapture();
} // namespace ImmutableAudience
