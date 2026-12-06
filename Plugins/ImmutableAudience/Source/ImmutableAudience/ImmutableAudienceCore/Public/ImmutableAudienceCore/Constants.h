#pragma once

// Wire-format constants. Mirrors unity-immutable-sdk Audience/Runtime/Core/Constants.cs.
#include <cstddef>

namespace imtbl::audience {

inline constexpr const char* kProductionBaseUrl = "https://api.immutable.com";
inline constexpr const char* kMessagesPath = "/v1/audience/messages";
inline constexpr const char* kConsentPath = "/v1/audience/tracking-consent";
inline constexpr const char* kConfigPath = "/v1/audience/config";  // PROPOSED, not live: see docs/audience-roadmap.md
inline constexpr const char* kPublishableKeyHeader = "x-immutable-publishable-key";

inline constexpr int kDefaultFlushIntervalSeconds = 5;
inline constexpr int kDefaultFlushSize = 20;
inline constexpr int kMaxBatchSize = 100;
inline constexpr int kStaleEventDays = 30;
inline constexpr int kDefaultPauseTimeoutSeconds = 30;
inline constexpr int kMaxConsentRetryDelaySeconds = 300;  // cap on the consent-sync retry delay
// Bound on queued event files, so a long offline stretch cannot fill the disk. Oldest dropped first.
inline constexpr std::size_t kDefaultMaxQueuedEvents = 10000;
inline constexpr std::size_t kMaxFieldLength = 256;  // Backend schema limit, in characters.

// PENDING BACKEND CONFIRMATION: Unity sends surface "unity", library
// "com.immutable.audience" and consent source "UnitySDK". These Unreal values are
// proposals; confirm the backend accepts them before the first release.
inline constexpr const char* kLibraryName = "com.immutable.audience";
inline constexpr const char* kSurface = "unreal";
inline constexpr const char* kConsentSource = "UnrealSDK";

}  // namespace imtbl::audience
