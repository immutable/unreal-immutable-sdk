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

// kEraseFailed: a file that should be gone (the identity file, a queued event file) could not be deleted. The SDK never
// sends or reuses it and tries to delete it again at the next start and before consent is raised.
enum class ErrorCode {
  kFlushFailed,
  kValidationRejected,
  kConsentSyncFailed,
  kNetworkError,
  kConsentPersistFailed,
  kEraseFailed
};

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

// Outcome of an API call that validates its arguments.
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

struct AutocaptureGroupConfig {
  bool enabled = true;
  // Later events in a session are dropped. 0 or less captures nothing.
  int max_events_per_session = kDefaultAutocapturePerSession;
  // Share of sessions that send this group, 0 to 1 (out of range is clamped, NaN counts as 0). Decided once per session.
  double session_sample_rate = 1.0;
};

// Switches and limits for the events the SDK sends on its own.
struct AutocaptureConfig {
  AutocaptureGroupConfig scenes;  // scene_loaded and scene_unloaded: map loads and streamed-in sublevels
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
  int events_before_disk_save = 20;  // events held in memory before they are written to the disk queue
  std::size_t max_queued_events = 10000;  // disk queue cap; oldest dropped first
  // A pause longer than this rolls the session on resume.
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
  // Where the platform layer keeps the advertising ID and install referrer (not owned). Used at every consent change
  // and erase whether or not attribution is on, so a file from an earlier build is still deleted. Null where there is none.
  class IAdIdStore* ad_id_store = nullptr;
  AutocaptureConfig autocapture;
  std::function<void(const AudienceError&)> on_error;
  std::function<void(const std::string&)> on_log;      // diagnostic lines, optional
  std::function<void(const std::string&)> on_warning;  // something the game should fix, optional
};

}  // namespace imtbl::audience
