#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ImmutableAudienceCore/Constants.h"
#include "ImmutableAudienceCore/Value.h"

namespace imtbl::audience {

enum class ConsentLevel { kNone = 0, kAnonymous = 1, kFull = 2 };

const char* ToString(ConsentLevel level);
inline bool CanTrack(ConsentLevel l) { return l != ConsentLevel::kNone; }
inline bool CanIdentify(ConsentLevel l) { return l == ConsentLevel::kFull; }

enum class IdentityType { kPassport, kSteam, kEpic, kGoogle, kApple, kDiscord, kEmail, kCustom };

const char* ToString(IdentityType type);

enum class ErrorCode { kFlushFailed, kValidationRejected, kConsentSyncFailed, kNetworkError, kConsentPersistFailed };

struct RejectionError {
  std::string field, code, message;
};
struct MessageRejection {
  std::string message_id;
  std::vector<RejectionError> errors;
};
struct AudienceError {
  ErrorCode code;
  std::string message;
  std::vector<MessageRejection> rejections;
};

// Outcome of an API call that validates its arguments. Unity throws; the core reports.
struct Result {
  bool ok = true;
  std::string message;
  static Result Ok() { return {}; }
  static Result Fail(std::string m) { return {false, std::move(m)}; }
};

// Outcome of a flush: ok when every queued event was sent, otherwise the first problem that stopped it. Events the
// server could not take stay queued and are retried; events it rejected are dropped and reported.
struct FlushResult {
  bool ok = true;
  std::string message;
};

// SKAdNetwork 4 coarse conversion value (iOS 16.1+). kNone sends the fine value alone.
enum class SkanCoarse { kNone, kLow, kMedium, kHigh };

struct AutocaptureGroupConfig {
  bool enabled = true;
  // Later events in a session are dropped. 0 or less captures nothing.
  int max_events_per_session = kDefaultAutocapturePerSession;
  // Share of sessions that send this group, 0 to 1 (out of range is clamped, NaN counts as 0). Decided once per session.
  double session_sample_rate = 1.0;
};

// Switches and limits for the events the SDK sends on its own. Defaults match Unity's AutocaptureConfig.
struct AutocaptureConfig {
  AutocaptureGroupConfig scenes;  // scene_loaded and scene_unloaded: an Unreal map load is the equivalent
  AutocaptureGroupConfig first_launch;
  AutocaptureGroupConfig app_updated;
  AutocaptureGroupConfig button_clicks;
  AutocaptureConfig() {
    first_launch.max_events_per_session = 1;
    app_updated.max_events_per_session = 1;
    button_clicks.enabled = false;
  }
};

struct Config {
  std::string publishable_key;       // required
  std::string base_url;              // empty = production
  ConsentLevel consent = ConsentLevel::kNone;  // default if none persisted
  std::string distribution_platform;  // lower-cased on Init
  bool test_mode = false;
  int flush_interval_seconds = 5;
  int flush_size = 20;
  std::size_t max_queued_events = 10000;  // disk queue cap; oldest dropped first
  // A pause longer than this rolls the session on resume. 30 matches the Unity SDK, where it is fixed.
  int session_pause_timeout_seconds = kDefaultPauseTimeoutSeconds;
  // Uniform [0, 1) source for retry jitter. Empty = a real random generator; tests pass a fixed value.
  std::function<double()> jitter;
  std::string library_version;        // reported as context.libraryVersion
  // Properties for game_launch. A "version" string drives first_launch / app_updated.
  Value launch_properties = Value::MakeObject();
  // Extra members merged into every message's "context" (engine, OS, ...).
  Value context = Value::MakeObject();
  // Mobile attribution: off unless switched on AND the platform layer supplies a provider (not owned).
  bool enable_mobile_attribution = false;
  class IAttributionProvider* attribution = nullptr;
  // iOS: hold game_launch up to this long while the ATT prompt is unanswered, so it can carry the answer. 0 = send at once.
  double att_wait_seconds = 0;
  AutocaptureConfig autocapture;
  std::function<void(const AudienceError&)> on_error;
  std::function<void(const std::string&)> on_log;      // diagnostic lines, optional
  std::function<void(const std::string&)> on_warning;  // something the game should fix, optional
};

}  // namespace imtbl::audience
