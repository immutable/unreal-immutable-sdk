#pragma once

#include <functional>
#include <string>
#include <vector>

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

// SKAdNetwork 4 coarse conversion value (iOS 16.1+). kNone sends the fine value alone.
enum class SkanCoarse { kNone, kLow, kMedium, kHigh };

// "When this event is tracked, send this SKAdNetwork conversion value." min_value > 0 also needs the event's "value"
// property (a number or numeric string) to be at least that, so revenue buckets work for a single-currency game.
struct SkanRule {
  std::string event;
  int fine = 0;  // 0-63
  SkanCoarse coarse = SkanCoarse::kNone;
  bool lock_window = false;  // needs a coarse value
  double min_value = 0;
};

enum class PushProvider { kApns, kFcm };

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
  int session_pause_timeout_seconds = 30;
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
  // Events never sent (by name), for example a noisy one. Remote config can add to this.
  std::vector<std::string> blocked_events;
  // iOS conversion values driven by the events the game tracks (see SkanRule). Remote config can replace them.
  std::vector<SkanRule> skan_rules;
  // Ask the backend for a restrictive config at start (see ApplyRemoteConfig). Off: the endpoint is only proposed.
  bool fetch_remote_config = false;
  bool autocapture_first_launch = true;
  bool autocapture_app_updated = true;
  std::function<void(const AudienceError&)> on_error;
  std::function<void(const std::string&)> on_log;  // diagnostic lines, optional
};

}  // namespace imtbl::audience
