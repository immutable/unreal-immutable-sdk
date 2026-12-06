#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "ImmutableAudienceCore/Attribution.h"
#include "ImmutableAudienceCore/DeepLink.h"
#include "ImmutableAudienceCore/EventQueue.h"
#include "ImmutableAudienceCore/MessageBuilder.h"
#include "ImmutableAudienceCore/Ports.h"
#include "ImmutableAudienceCore/Session.h"
#include "ImmutableAudienceCore/Stores.h"
#include "ImmutableAudienceCore/Transport.h"
#include "ImmutableAudienceCore/TypedEvents.h"
#include "ImmutableAudienceCore/Types.h"

namespace imtbl::audience {

// The Audience client. Engine-independent and single-threaded: call everything, and
// deliver every IHttpClient callback, on one thread. The owner calls Tick() regularly
// (every frame is fine) to drive heartbeats, disk flushes and sends.
class Client {
 public:
  struct Deps {
    IClock& clock;
    IIdGenerator& ids;
    IFileStore& files;
    IHttpClient& http;
  };

  explicit Client(Deps deps);
  ~Client();
  Client(const Client&) = delete;
  Client& operator=(const Client&) = delete;

  // Fails if publishable_key is empty. A second call while initialised is ignored.
  Result Init(const Config& config);
  bool initialized() const { return initialized_; }
  ConsentLevel consent() const { return consent_; }
  std::string AnonymousId();  // empty at consent None
  // The ID to hand to the store as the buyer's account token (Apple appAccountToken, Google
  // obfuscatedExternalAccountId) so the backend can join store notifications to this player. Empty at None.
  std::string PurchaseAccountId();
  std::string SessionId() const { return session_ ? session_->id() : std::string(); }

  // Validation errors are returned, never thrown. Before Init, or below the needed
  // consent, calls are silent no-ops that return Ok.
  Result Track(const std::string& event_name, const Value& properties = Value());
  Result Track(const Event& event) { return Track(event.name, event.properties); }
  Result Identify(const std::string& user_id, IdentityType type, const Value& traits = Value());
  Result Alias(const std::string& from_id, IdentityType from_type, const std::string& to_id, IdentityType to_type);

  // Logs out: drops every unsent event (call Flush first to keep them), rotates the
  // anonymous id and starts a new session. The device id is kept.
  void Reset();
  void SetConsent(ConsentLevel level);
  // "Stop and forget": consent becomes None (the backend is told), identifiers are deleted and every unsent
  // event is dropped. Use for an in-game "delete my data" control. Call Flush first to keep queued events.
  void EraseAndStop();
  // A link opened the app. Sends deep_link_opened with the allow-listed campaign parameters only (see
  // DeepLink.h); nothing is sent when the link has none. PENDING BACKEND CONFIRMATION: the event name.
  Result TrackDeepLink(const std::string& url);
  // iOS: call when the ATT prompt resolves (or the app resumes) so tracking_authorization_changed can fire.
  void NotifyTrackingAuthorization(std::optional<int> known_status = std::nullopt);
  // Engage: hand the push token to the backend (Full consent: it is a way to reach one player). The game or its push
  // plugin supplies it; the SDK never fetches one. Sent as push_token_registered, once per distinct token.
  Result RegisterPushToken(const std::string& token, PushProvider provider);
  // Engage: the player's notification permission (Anonymous and Full). Sent as push_permission_changed the first time
  // and whenever it changes.
  Result SetPushPermission(bool granted);
  // A backend config, restrictive only: it can block events, switch collection off, slow the flush and set SKAdNetwork
  // rules, never switch anything on. Values are clamped. Fetched at start when Config::fetch_remote_config is on.
  // Shape: {"enabled":bool,"flushIntervalSeconds":int,"blockedEvents":[name],
  //         "skanRules":[{"event":name,"fine":0-63,"coarse":"low|medium|high","lockWindow":bool,"minValue":number}]}
  Result ApplyRemoteConfig(const std::string& json);
  // Settings that look wrong or have no effect; also logged at Init. For setup checks and for agents.
  static std::vector<std::string> Diagnose(const Config& config);
  struct Status {
    bool initialized = false;
    ConsentLevel consent = ConsentLevel::kNone;
    std::size_t queued_on_disk = 0;
    std::size_t consent_syncs_pending = 0;
    bool enabled = true;  // false after a remote kill switch
    std::vector<std::string> warnings;  // Diagnose output from Init
  };
  Status GetStatus();
  // iOS: sends a SKAdNetwork conversion value. A no-op without attribution; see Attribution::UpdateSkan.
  Result UpdateSkanConversionValue(int fine, SkanCoarse coarse = SkanCoarse::kNone, bool lock_window = false);

  // Sends everything queued, then calls done (also when offline or backing off).
  void Flush(std::function<void()> done = nullptr);
  // Ends the session and persists queued events. They are sent on the next launch, or
  // call Flush first and Shutdown from its callback for a best-effort send.
  void Shutdown();

  void Tick();
  void OnPause();
  void OnResume();
  // Mobile background: pauses the session, writes buffered events to disk and starts a send, because the OS may
  // kill the app before it returns. Pair with OnResume.
  void OnBackground();

  // For tests and diagnostics.
  std::size_t QueuedOnDisk() { return queue_ ? queue_->DiskCount() : 0; }

 private:
  struct ConsentSync {
    std::string body;
    std::string file;  // name in ConsentSyncStore, empty if it could not be persisted
    int attempt = 0;
    std::optional<std::chrono::system_clock::time_point> next_at;
    bool in_flight = false;
  };

  void Log(const std::string& line) const;
  void NotifyError(ErrorCode code, std::string message);
  void EnqueueTrack(const std::string& name, const Value& props, const std::string& session_id,
                    std::optional<std::chrono::system_clock::time_point> ts);
  void EnqueueMessage(Value msg);
  void TrackOrHold(const std::string& name, const Value& props);
  void SendPending();
  void SendNext();
  void EnqueueGameLaunch();
  void RunFlush();
  void FinishFlush();
  void StartConsentSync(ConsentLevel level, const std::string& anonymous_id);
  void TickConsentSync();
  void SendConsentSync(const std::shared_ptr<ConsentSync>& sync);
  void FetchRemoteConfig();
  bool IsBlocked(const std::string& name) const;
  std::unique_ptr<Session> MakeSession();

  Deps d_;
  Config config_;
  bool initialized_ = false;
  ConsentLevel consent_ = ConsentLevel::kNone;
  std::string user_id_;
  std::optional<IdentityType> identity_type_;

  std::unique_ptr<ConsentStore> consent_store_;
  std::unique_ptr<ConsentSyncStore> consent_sync_store_;
  std::unique_ptr<IdentityStore> identity_;
  std::unique_ptr<EventQueue> queue_;
  std::unique_ptr<Attribution> attribution_;
  // game_launch held back while the iOS ATT prompt is unanswered (Config::att_wait_seconds).
  bool launch_pending_ = false;
  std::chrono::system_clock::time_point launch_deadline_;
  std::unique_ptr<Transport> transport_;
  std::unique_ptr<Session> session_;
  std::optional<BuilderEnv> env_;
  bool enabled_ = true;                     // remote kill switch
  std::vector<std::string> remote_blocked_;  // blocked_events from remote config
  std::vector<std::string> warnings_;

  std::vector<std::pair<std::string, Value>> pending_autocapture_;
  std::vector<std::shared_ptr<ConsentSync>> consent_syncs_;
  std::vector<std::function<void()>> flush_waiters_;
  bool flushing_ = false;
  bool in_flight_ = false;
  bool more_pending_ = false;
  std::chrono::system_clock::time_point last_drain_{}, next_send_{};
  std::function<double()> jitter_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace imtbl::audience
