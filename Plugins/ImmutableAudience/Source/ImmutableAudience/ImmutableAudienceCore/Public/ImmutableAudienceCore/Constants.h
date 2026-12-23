#pragma once

// Wire-format constants.
#include <cstddef>

namespace imtbl::audience {

inline constexpr const char* kProductionBaseUrl = "https://api.immutable.com";
inline constexpr const char* kMessagesPath = "/v1/audience/messages";
inline constexpr const char* kConsentPath = "/v1/audience/tracking-consent";
inline constexpr const char* kPublishableKeyHeader = "x-immutable-publishable-key";

inline constexpr int kDefaultBatchSize = 20;  // events in one request
inline constexpr int kMaxBatchSize = 100;
inline constexpr int kStaleEventDays = 30;
inline constexpr int kDefaultPauseTimeoutSeconds = 30;
inline constexpr int kMaxConsentRetryDelaySeconds = 300;  // cap on the consent-sync retry delay
inline constexpr int kHeldConsentRetrySeconds = 30;       // how often a held consent record retries its delete and its listing
// How long game_launch waits for the advertising ID read before it goes out without it.
inline constexpr int kGameLaunchHoldSeconds = 5;
// Bound on queued event files, so a long offline stretch cannot fill the disk. Oldest dropped first.
inline constexpr std::size_t kDefaultMaxQueuedEvents = 10000;
inline constexpr std::size_t kMaxFieldLength = 256;  // Backend schema limit, in characters.
inline constexpr int kDefaultAutocapturePerSession = 50;

// The event gateway accepts surface unreal, any library name up to 256 characters and any consent source up to
// 128 characters.
inline constexpr const char* kLibraryName = "com.immutable.audience";
inline constexpr const char* kSurface = "unreal";
inline constexpr const char* kConsentSource = "UnrealSDK";

}  // namespace imtbl::audience
