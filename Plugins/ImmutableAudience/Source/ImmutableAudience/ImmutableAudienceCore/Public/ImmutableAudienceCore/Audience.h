#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "ImmutableAudienceCore/Attribution.h"
#include "ImmutableAudienceCore/Autocapture.h"
#include "ImmutableAudienceCore/EraseMarker.h"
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
  // The per-device id. Reset keeps it, unlike the anonymous id. Empty at consent None and before Init.
  std::string DeviceId();
  std::string SessionId() const { return session_ ? session_->id() : std::string(); }
  // From the last Identify. Empty or unset after Reset, below Full consent and before Init.
  const std::string& UserId() const { return user_id_; }
  std::optional<IdentityType> CurrentIdentityType() const { return identity_type_; }

  // Validation errors are returned, never thrown. Before Init, or below the needed
  // consent, calls are silent no-ops that return Ok.
  Result Track(const std::string& event_name, const Value& properties = Value());
  Result Track(const Event& event) { return Track(event.name, event.properties); }
  Result Identify(const std::string& user_id, IdentityType type, const Value& traits = Value());
  Result Alias(const std::string& from_id, IdentityType from_type, const std::string& to_id, IdentityType to_type);

  // Logs out: drops every unsent event (call Flush first to keep them), rotates the
  // anonymous id and starts a new session. The device id is kept.
  void Reset();
  // None keeps events already queued (EraseAndStop drops them), but drops a game_launch still waiting for the
  // advertising ID. Below Full the advertising ID and the cached install referrer are deleted. An identity or ad ID
  // file that cannot be deleted is reported like EraseAndStop does.
  void SetConsent(ConsentLevel level);
  // "Stop and forget": consent becomes None (the backend is told when the level changes), identifiers are deleted and
  // every unsent event is dropped, a held game_launch included, with the advertising ID and the cached install
  // referrer. Use for an in-game "delete my data" control. Call Flush first to keep queued events. A file the OS
  // refuses to delete (a locked file, say) is reported once with ErrorCode::kEraseFailed. The SDK lists such files (see
  // EraseMarker), never sends, reads or reuses them, and deletes them again at the next Init and before consent is
  // raised above None.
  void EraseAndStop();
  // Settings that look wrong or have no effect; also logged at Init. For setup checks and for agents.
  static std::vector<std::string> Diagnose(const Config& config);
  // Unsent events, in memory and on disk. Files the erase marker lists are not counted. 0 before Init and after Shutdown.
  std::size_t QueueSize() { return initialized_ && queue_ ? queue_->InMemoryCount() + queue_->DiskCount() : 0; }

  // Sends everything queued, then calls done once with the outcome (also when offline or backing off). done sees
  // ok = false, with the reason, when events were left queued or rejected, or the SDK is not initialised.
  void Flush(std::function<void(const FlushResult&)> done = nullptr);
  // Ends the session and persists queued events. They are sent on the next launch, or
  // call Flush first and Shutdown from its callback for a best-effort send. Init works again afterwards.
  void Shutdown();

  // Level hooks. A map load is single; a streamed-in sublevel is additive, and
  // the handle tells two loaded sublevels apart. Loads are remembered before Init and while the group is off, so
  // previous_scene_name stays right. Only an additive level whose load was reported gets an unload event.
  void OnSceneLoaded(const std::string& scene_name, bool additive, long long handle = 0);
  void OnSceneUnloaded(long long handle = 0);
  // A button press. An empty element_id is skipped, and an empty scene_name falls back to the current map.
  void OnButtonClicked(const std::string& element_id, const std::string& element_type = kButtonElementType,
                       const std::string& scene_name = std::string());
  // True while the SDK runs with the group switched on. Hooks check it so a group that is off costs nothing.
  bool IsAutocaptureEnabled(AutocaptureGroup group) const;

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

  struct HeldLaunch {
    Value base;         // launch_properties and distribution_platform
    Value attribution;  // from Attribution::LaunchProperties, without the advertising ID
    std::string session_id;
    std::chrono::system_clock::time_point at;
    bool gaid_allowed = true;  // false once consent has dropped below Full while held
  };

  void Log(const std::string& line) const;
  void NotifyError(ErrorCode code, std::string message);
  void EnqueueTrack(const std::string& name, const Value& props, const std::string& session_id,
                    std::optional<std::chrono::system_clock::time_point> ts);
  void EnqueueMessage(Value msg);
  void TrackOrHold(AutocaptureGroup group, const std::string& name, const Value& props);
  bool TrackAutocapture(AutocaptureGroup group, const std::string& name, const Value& props);
  void WarnIfNameClashes(const std::string& name);
  void Warn(const std::string& line) const;
  void OnTransportError(const AudienceError& error);
  void SendPending();
  void SendNext();
  void EnqueueGameLaunch();
  // Sends the held game_launch with the Init timestamp: with the advertising ID when the read is done and consent is
  // still Full, without it otherwise. Nothing to do when none is held.
  void ReleaseGameLaunch();
  void SendGameLaunch(const HeldLaunch& launch);
  void RunFlush();
  void FinishFlush();
  bool PersistConsent(ConsentLevel level);

  // What a retry of an earlier erase left behind. report: erase files are still there, so the game is told.
  struct EraseRetry {
    bool report = false;
    bool record_saved = true;
    EraseMarker left;
  };
  // What a consent change could not do. The caller reports it, last, because every error callback may end the run.
  struct ConsentChange {
    bool persisted = true;
    EraseMarker not_deleted;  // ID files left behind, already listed in the marker. Empty when erasing.
    bool record_saved = true;
  };
  // erasing: EraseAndStop is the caller. It gets the files this change could not delete in its own list, and
  // records and reports them itself.
  ConsentChange ChangeConsent(ConsentLevel level, EraseMarker* erasing);
  EraseRetry RetryPendingErase(bool also_identity);
  // Asks the ad ID store to delete these cache files. Without a store there is nothing to delete.
  void DeleteAdIds(const std::set<std::string>& names, std::set<std::string>* survivors);
  void ReportEraseRetry(const EraseRetry& retry);
  void ReportStuckFiles();
  void StartConsentSync(ConsentLevel level, const std::string& anonymous_id);
  void TickConsentSync();
  void SendConsentSync(const std::shared_ptr<ConsentSync>& sync);
  void FinishConsentSync(const std::shared_ptr<ConsentSync>& sync);
  // True when the held record could be released, so the sending carries on.
  bool RetryHeldConsentSync();
  void WarnStuckConsentRecords();
  std::unique_ptr<Session> MakeSession();

  Deps d_;
  Config config_;
  bool initialized_ = false;
  bool erasing_ = false;
  ConsentLevel consent_ = ConsentLevel::kNone;
  std::string user_id_;
  std::optional<IdentityType> identity_type_;

  std::unique_ptr<ConsentStore> consent_store_;
  std::unique_ptr<ConsentSyncStore> consent_sync_store_;
  std::unique_ptr<IdentityStore> identity_;
  std::unique_ptr<EventQueue> queue_;
  std::unique_ptr<Attribution> attribution_;
  std::unique_ptr<Transport> transport_;
  std::unique_ptr<Session> session_;
  std::optional<BuilderEnv> env_;

  // first_launch and app_updated decided at Init while consent was too low. In memory only.
  struct PendingEvent {
    AutocaptureGroup group;
    std::string name;
    Value properties;
  };
  std::vector<PendingEvent> pending_autocapture_;
  // game_launch built at Init, waiting for the advertising ID read. In memory only.
  std::optional<HeldLaunch> held_launch_;
  std::unique_ptr<AutocaptureLimiter> autocapture_;
  SceneTracker scenes_;
  FlushResult flush_result_;
  std::string last_send_error_;
  std::vector<std::shared_ptr<ConsentSync>> consent_syncs_;
  std::vector<std::function<void(const FlushResult&)>> flush_waiters_;
  // Counts saves that narrow the erase marker. Kept across Shutdown and Init, so EraseAndStop can tell that a callback
  // restarted the client and erased again while it ran.
  unsigned long long erase_saves_ = 0;
  bool warned_stuck_consent_ = false;
  // Set when a delivered consent record could neither be deleted nor listed: it and the newer ones wait for the next start.
  bool consent_sync_held_ = false;
  bool flushing_ = false;
  bool in_flight_ = false;
  bool more_pending_ = false;
  std::chrono::system_clock::time_point last_drain_{}, next_send_{};
  std::function<double()> jitter_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  // Unlike alive_, which a Shutdown replaces, this expires only when the Client is destroyed.
  std::shared_ptr<bool> lifetime_ = std::make_shared<bool>(true);
};

}  // namespace imtbl::audience
