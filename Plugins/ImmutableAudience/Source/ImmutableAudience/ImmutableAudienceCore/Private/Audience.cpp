#include "ImmutableAudienceCore/Audience.h"

#include <algorithm>
#include <cctype>

#include "ImmutableAudienceCore/Constants.h"
#include "Strings.h"

namespace imtbl::audience {
namespace {

// connection|id  (exactly one '|', both sides non-empty)  or a UUID.
bool IsValidPassportId(const std::string& id) {
  const std::size_t bar = id.find('|');
  if (bar != std::string::npos && bar > 0 && bar + 1 < id.size() && id.find('|', bar + 1) == std::string::npos) {
    return true;
  }
  if (id.size() != 36) return false;
  for (std::size_t i = 0; i < id.size(); ++i) {
    const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
    if (dash ? id[i] != '-' : !std::isxdigit(static_cast<unsigned char>(id[i]))) return false;
  }
  return true;
}

constexpr const char* kIdentityNotErased =
    "Could not delete the saved anonymous and device IDs. They stay on disk and are used again if consent is raised.";

std::string BaseUrl(const Config& c) { return c.base_url.empty() ? kProductionBaseUrl : c.base_url; }

}  // namespace

Client::Client(Deps deps) : d_(deps) {}

Client::~Client() {
  if (initialized_) Shutdown();
}

// The callbacks are copied before they run: one that calls Shutdown and then Init replaces config_ underneath itself.
void Client::Log(const std::string& line) const {
  if (const auto cb = config_.on_log) cb(line);
}

void Client::Warn(const std::string& line) const {
  if (const auto cb = config_.on_warning) {
    cb(line);
  } else {
    Log(line);
  }
}

void Client::NotifyError(ErrorCode code, std::string message) {
  if (const auto cb = config_.on_error) cb(AudienceError{code, std::move(message), {}});
}

std::unique_ptr<Session> Client::MakeSession() {
  return std::make_unique<Session>(
      d_.clock, d_.ids,
      [this](const std::string& name, Value props, const std::string& sid, std::optional<Session::TimePoint> ts) {
        if (initialized_ && CanTrack(consent_)) EnqueueTrack(name, props, sid, ts);
      },
      std::chrono::seconds(std::max(1, config_.session_pause_timeout_seconds)));
}

void Client::EnqueueGameLaunch() {
  launch_pending_ = false;
  if (!CanTrack(consent_)) return;
  Value props = config_.launch_properties.IsObject() ? config_.launch_properties : Value::MakeObject();
  if (!config_.distribution_platform.empty()) props.Set("distribution_platform", config_.distribution_platform);
  // Attribution keys win over anything the app put in launch_properties.
  if (attribution_) {
    const Value attr = attribution_->LaunchProperties(consent_);
    if (const Value::Object* o = attr.AsObject()) {
      for (const auto& m : *o) props.Set(m.first, m.second);
    }
  }
  EnqueueTrack("game_launch", props.IsNonEmptyObject() ? props : Value(), SessionId(), std::nullopt);
}

Result Client::Init(const Config& config) {
  if (config.publishable_key.empty()) return Result::Fail("publishable_key is required");
  if (initialized_) {
    Log("Init called twice; ignoring");
    return Result::Ok();
  }
  config_ = config;
  std::transform(config_.distribution_platform.begin(), config_.distribution_platform.end(),
                 config_.distribution_platform.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (config_.flush_interval_seconds < 1) config_.flush_interval_seconds = 1;

  // Must be read before anything below creates the SDK folder.
  const bool had_prior_state = d_.files.Exists(kRootDir);
  consent_store_ = std::make_unique<ConsentStore>(d_.files);
  // A persisted level overrides the config default, so an earlier downgrade survives restart.
  consent_ = consent_store_->Load().value_or(config_.consent);
  autocapture_ = std::make_unique<AutocaptureLimiter>(config_.autocapture);
  // A level seen without consent must never surface in a later event.
  if (consent_ < MinimumConsent(AutocaptureGroup::kScenes)) scenes_.Reset();

  identity_ = std::make_unique<IdentityStore>(d_.files, d_.ids);
  queue_ = std::make_unique<EventQueue>(d_.files, d_.clock, d_.ids, config_.flush_size, config_.max_queued_events);
  jitter_ = config_.jitter ? config_.jitter : std::function<double()>(RandomUnit);
  transport_ = std::make_unique<Transport>(*queue_, d_.http, d_.clock, BaseUrl(config_) + kMessagesPath,
                                           config_.publishable_key,
                                           [this](const AudienceError& e) { OnTransportError(e); }, jitter_);
  consent_sync_store_ = std::make_unique<ConsentSyncStore>(d_.files, d_.clock);
  env_.emplace(BuilderEnv{d_.clock, d_.ids, config_.library_version, config_.test_mode});
  last_drain_ = next_send_ = d_.clock.NowUtc();
  initialized_ = true;

  // session_start goes out before game_launch so the stream shows the new id first.
  if (CanTrack(consent_)) {
    session_ = MakeSession();
    session_->Start();
  }

  if (config_.enable_mobile_attribution && config_.attribution) {
    attribution_ = std::make_unique<Attribution>(d_.files, *config_.attribution);
  }
  for (const std::string& w : Diagnose(config_)) Warn("setup: " + w);
  if (!initialized_) return Result::Ok();  // a log callback may have shut the SDK down

  if (CanTrack(consent_)) {
    if (attribution_ && config_.att_wait_seconds > 0 && config_.attribution->AttStatus() == 0) {
      launch_pending_ = true;  // released by Tick, an answer, or the deadline
      launch_deadline_ = d_.clock.NowUtc() + std::chrono::milliseconds(static_cast<long long>(config_.att_wait_seconds * 1000));
    } else {
      EnqueueGameLaunch();
    }
  }

  // The version is recorded at every consent level and with the groups switched off, so
  // a later change never sends a stale event. Events are held until consent allows them.
  std::string version;
  if (const Value* v = config_.launch_properties.Find("version")) {
    if (const std::string* s = v->AsString()) version = Trim(*s);
  }
  std::string previous;
  const LaunchKind kind = VersionTracker(d_.files).Observe(version, had_prior_state, &previous);
  if (kind == LaunchKind::kFirstLaunch) {
    TrackOrHold(AutocaptureGroup::kFirstLaunch, kFirstLaunchEvent, Value());
  } else if (kind == LaunchKind::kUpdated) {
    Value props = Value::MakeObject();
    props.Set("previous_version", previous).Set("version", version);
    TrackOrHold(AutocaptureGroup::kAppUpdated, kAppUpdatedEvent, props);
  }
  if (!initialized_) return Result::Ok();
  if (attribution_) {
    if (auto ref = attribution_->InstallReferrerProperties(consent_)) EnqueueTrack("install_referrer_received", *ref, SessionId(), std::nullopt);
    if (!launch_pending_) NotifyTrackingAuthorization();
  }

  // Consent changes the backend has not acknowledged yet (offline opt-out, killed app) are sent now.
  for (auto& p : consent_sync_store_->Load()) {
    auto sync = std::make_shared<ConsentSync>();
    sync->body = std::move(p.body);
    sync->file = std::move(p.name);
    consent_syncs_.push_back(std::move(sync));
  }
  TickConsentSync();
  return Result::Ok();
}

void Client::NotifyTrackingAuthorization(std::optional<int> known_status) {
  if (!initialized_ || !attribution_) return;
  if (launch_pending_) {  // the awaited answer: game_launch carries it
    EnqueueGameLaunch();
    return;
  }
  if (auto change = attribution_->TrackingChange(consent_, known_status)) {
    EnqueueTrack("tracking_authorization_changed", *change, SessionId(), std::nullopt);
  }
}

std::string Client::AnonymousId() { return initialized_ ? identity_->AnonymousId(consent_) : std::string(); }

std::string Client::DeviceId() { return initialized_ ? identity_->DeviceId(consent_) : std::string(); }

void Client::EnqueueMessage(Value msg) {
  if (config_.context.IsNonEmptyObject()) {
    Value ctx = msg.Find("context") ? *msg.Find("context") : Value::MakeObject();
    for (const auto& m : *config_.context.AsObject()) ctx.Set(m.first, m.second);
    msg.Set("context", std::move(ctx));
  }
  queue_->Enqueue(std::move(msg));
}

void Client::EnqueueTrack(const std::string& name, const Value& props, const std::string& session_id,
                          std::optional<std::chrono::system_clock::time_point> ts) {
  if (!CanTrack(consent_)) return;
  Identity who;
  who.anonymous_id = identity_->AnonymousId(consent_);
  who.device_id = identity_->DeviceId(consent_);
  if (consent_ == ConsentLevel::kFull) {
    who.user_id = user_id_;
    if (identity_type_) who.identity_type = ToString(*identity_type_);
  }
  who.session_id = session_id;
  EnqueueMessage(BuildTrack(*env_, name, who, ToString(consent_), props, ts));
}

// Applies the group's switch, sampling and cap, then queues. Returns true if the event was queued.
bool Client::TrackAutocapture(AutocaptureGroup group, const std::string& name, const Value& props) {
  if (!initialized_ || !autocapture_) return false;
  const std::string session_id = SessionId();
  const AutocaptureLimiter::Admission a = autocapture_->TryAdmit(group, consent_, session_id);
  if (a.first_time_limited) Log("Autocapture cap reached for " + name + ". Later events this session are dropped.");
  if (!a.allowed) return false;
  EnqueueTrack(name, props, session_id, std::nullopt);
  return true;
}

void Client::TrackOrHold(AutocaptureGroup group, const std::string& name, const Value& props) {
  if (consent_ < MinimumConsent(group)) {
    pending_autocapture_.push_back({group, name, props});
    return;
  }
  TrackAutocapture(group, name, props);
}

void Client::SendPending() {
  auto items = std::move(pending_autocapture_);
  pending_autocapture_.clear();
  for (auto& it : items) TrackOrHold(it.group, it.name, it.properties);  // still below its minimum: held again
}

// Only a game's own Track comes through here. The SDK's own events enqueue directly, so they never warn.
void Client::WarnIfNameClashes(const std::string& name) {
  if (!autocapture_) return;
  AutocaptureGroup group = AutocaptureGroup::kScenes;
  if (autocapture_->NoteNameClash(name, consent_, &group)) {
    Warn("Track(\"" + name + "\") sends an event the SDK already captures automatically, so it will arrive twice. " +
         "Remove this call, or switch off " + GroupLabel(group) + " in the SDK settings.");
  } else if (autocapture_->NoteBuiltInClash(name, consent_)) {
    Warn("Track(\"" + name + "\") uses an event name the SDK always sends itself, and it cannot be switched off, " +
         "so it will arrive twice. Use a different event name.");
  }
}

void Client::OnSceneLoaded(const std::string& scene_name, bool additive, long long handle) {
  // Before Init consent is unknown: the level is kept, and Init forgets it if consent turns out too low.
  if (initialized_ && consent_ < MinimumConsent(AutocaptureGroup::kScenes)) return;
  const std::string previous = scenes_.RecordLoad(scene_name, additive);
  if (additive) scenes_.Untrack(handle);  // a reused handle must not keep the old level's name
  Value props = Value::MakeObject();
  props.Set("scene_name", scene_name).Set("load_mode", additive ? "additive" : "single");
  if (!previous.empty()) props.Set("previous_scene_name", previous);
  if (TrackAutocapture(AutocaptureGroup::kScenes, kSceneLoaded, props) && additive) scenes_.TrackAdditive(handle, scene_name);
}

void Client::OnSceneUnloaded(long long handle) {
  std::string scene_name;
  if (!scenes_.TryRecordUnload(handle, &scene_name)) return;
  Value props = Value::MakeObject();
  props.Set("scene_name", scene_name).Set("load_mode", "additive");
  TrackAutocapture(AutocaptureGroup::kScenes, kSceneUnloaded, props);
}

// A click with no name says nothing about which button it was, so it is skipped and does not spend the cap.
void Client::OnButtonClicked(const std::string& element_id, const std::string& element_type, const std::string& scene_name) {
  if (!initialized_ || element_id.empty()) return;
  Value props = Value::MakeObject();
  props.Set("element_id", element_id).Set("element_type", element_type);
  const std::string& scene = scene_name.empty() ? scenes_.screen() : scene_name;
  if (!scene.empty()) props.Set("scene_name", scene);
  TrackAutocapture(AutocaptureGroup::kButtonClicks, kButtonClicked, props);
}

bool Client::IsAutocaptureEnabled(AutocaptureGroup group) const {
  return initialized_ && autocapture_ && autocapture_->IsEnabled(group);
}

Result Client::Track(const std::string& event_name, const Value& properties) {
  if (!initialized_) return Result::Ok();
  if (event_name.empty()) return Result::Fail("event name must not be empty");
  std::size_t n = 0;
  if (const char* const* required = ReservedRequiredProperties(event_name, &n)) {
    std::string missing;
    for (std::size_t i = 0; i < n; ++i) {
      if (!properties.Find(required[i])) missing += (missing.empty() ? "" : ", ") + std::string(required[i]);
    }
    if (!missing.empty()) return Result::Fail("'" + event_name + "' is missing required properties: " + missing);
  }
  if (!CanTrack(consent_)) return Result::Ok();
  WarnIfNameClashes(event_name);
  if (!initialized_) return Result::Ok();  // the warning callback may have shut the SDK down
  EnqueueTrack(event_name, properties, SessionId(), std::nullopt);
  return Result::Ok();
}

Result Client::Identify(const std::string& user_id_in, IdentityType type, const Value& traits) {
  if (!initialized_) return Result::Ok();
  // Validate before the consent check so a caller bug is reported at any level.
  if (user_id_in.empty()) return Result::Fail("userId must not be empty");
  const std::string user_id = Trim(user_id_in);
  if (type == IdentityType::kPassport && !IsValidPassportId(user_id)) {
    return Result::Fail("'" + user_id + "' is not a Passport id (expected connection|id or a UUID)");
  }
  if (!CanIdentify(consent_)) {
    Log(std::string("Identify discarded: consent is ") + ToString(consent_) + ", Full required");
    return Result::Ok();
  }
  user_id_ = user_id;
  identity_type_ = type;
  Identity who;
  who.anonymous_id = identity_->AnonymousId(consent_);
  who.device_id = identity_->DeviceId(consent_);
  who.user_id = user_id;
  who.identity_type = ToString(type);
  who.session_id = SessionId();
  EnqueueMessage(BuildIdentify(*env_, who, ToString(consent_), traits));
  return Result::Ok();
}

Result Client::Alias(const std::string& from_in, IdentityType from_type, const std::string& to_in, IdentityType to_type) {
  if (!initialized_) return Result::Ok();
  if (from_in.empty() || to_in.empty()) return Result::Fail("fromId and toId must not be empty");
  const std::string from = Trim(from_in), to = Trim(to_in);
  if (from == to) return Result::Fail("fromId and toId must differ");
  if (from_type == IdentityType::kPassport && !IsValidPassportId(from)) return Result::Fail("fromId is not a Passport id");
  if (to_type == IdentityType::kPassport && !IsValidPassportId(to)) return Result::Fail("toId is not a Passport id");
  if (!CanIdentify(consent_)) {
    Log(std::string("Alias discarded: consent is ") + ToString(consent_) + ", Full required");
    return Result::Ok();
  }
  Identity who;
  who.anonymous_id = identity_->AnonymousId(consent_);
  who.device_id = identity_->DeviceId(consent_);
  who.session_id = SessionId();
  EnqueueMessage(BuildAlias(*env_, from, ToString(from_type), to, ToString(to_type), who, ToString(consent_)));
  return Result::Ok();
}

void Client::Reset() {
  if (!initialized_) return;
  user_id_.clear();
  identity_type_.reset();
  // The old session's session_end is enqueued and then purged with everything else,
  // as in Unity: a logout drops the previous player's unsent events.
  if (session_) session_->End();
  queue_->PurgeAll();
  identity_->RotateAnonymous();
  session_ = CanTrack(consent_) ? MakeSession() : nullptr;
  if (session_) session_->Start();
}

void Client::SetConsent(ConsentLevel level) {
  if (!initialized_ || level == consent_) return;
  const ConsentLevel previous = consent_;
  // Captured for the backend audit trail before any wipe. Upgrading from None creates the id.
  const std::string anonymous_id =
      previous == ConsentLevel::kNone ? identity_->AnonymousId(level) : identity_->Peek();

  consent_ = level;
  if (attribution_) attribution_->OnConsentChanged(level);
  if (level != ConsentLevel::kFull) {  // a downgrade out of Full drops the user id
    user_id_.clear();
    identity_type_.reset();
  }
  std::unique_ptr<Session> old_session;
  if (level == ConsentLevel::kNone) {
    old_session = std::move(session_);
    scenes_.Reset();
  } else if (previous == ConsentLevel::kNone && !session_) {
    session_ = MakeSession();
  }

  const bool persisted = PersistConsent(level);

  bool identity_erased = true;
  if (level == ConsentLevel::kNone) {
    // Gated out: consent is already None, so session_end is not recorded. Events already
    // queued keep the level they were captured at; they are not purged.
    if (old_session) old_session->End();
    identity_erased = identity_->Reset();
  }
  if (session_ && previous == ConsentLevel::kNone) session_->Start();
  if (level != ConsentLevel::kNone) SendPending();

  if (initialized_) StartConsentSync(level, anonymous_id);
  if (!identity_erased) Warn(kIdentityNotErased);
  // Last, because the error callback may call Shutdown.
  if (!persisted) NotifyError(ErrorCode::kConsentPersistFailed, "Consent persist failed");
}

void Client::EraseAndStop() {
  if (!initialized_ || erasing_) return;  // erasing_: an error handler that retries must not recurse while saves fail
  erasing_ = true;
  const std::weak_ptr<bool> alive = alive_;
  launch_pending_ = false;
  pending_autocapture_.clear();  // a held first_launch is an unsent event too
  queue_->PurgeAll();  // before SetConsent: its error callback may call Shutdown, which would save these events
  if (consent_ != ConsentLevel::kNone) {
    SetConsent(ConsentLevel::kNone);
  } else {
    // SetConsent returns early at None, so nothing would be saved and the next launch would use the config default.
    if (attribution_) attribution_->OnConsentChanged(ConsentLevel::kNone);
    const bool identity_erased = identity_->Reset();
    const bool persisted = PersistConsent(ConsentLevel::kNone);
    if (!identity_erased) Warn(kIdentityNotErased);
    if (!persisted) NotifyError(ErrorCode::kConsentPersistFailed, "Consent persist failed");
  }
  if (!alive.expired()) erasing_ = false;  // an error callback may have shut the client down or destroyed it
}

// A None that cannot be saved must not leave an older, more permissive level for the next launch.
bool Client::PersistConsent(ConsentLevel level) {
  if (consent_store_->Save(level) || consent_store_->Save(level)) return true;
  if (level == ConsentLevel::kNone) consent_store_->Clear();
  return false;
}

void Client::StartConsentSync(ConsentLevel level, const std::string& anonymous_id) {
  Value body = Value::MakeObject();
  body.Set("status", ToString(level)).Set("source", kConsentSource);
  // An explicit null lets the backend tell "unknown" from "missing".
  body.Set("anonymousId", anonymous_id.empty() ? Value() : Value(anonymous_id));
  auto sync = std::make_shared<ConsentSync>();
  sync->body = body.ToJson();
  sync->file = consent_sync_store_->Add(sync->body);  // survives a restart until the backend acknowledges it
  consent_syncs_.push_back(std::move(sync));
  TickConsentSync();
}

// Oldest first, one at a time, so the backend ends on the player's latest choice.
void Client::TickConsentSync() {
  const auto now = d_.clock.NowUtc();
  while (!consent_syncs_.empty()) {
    const std::shared_ptr<ConsentSync> sync = consent_syncs_.front();
    if (sync->in_flight || (sync->next_at && now < *sync->next_at)) return;
    SendConsentSync(sync);
    if (!consent_syncs_.empty() && consent_syncs_.front() == sync) return;  // awaiting a response or a retry
  }
}

void Client::SendConsentSync(const std::shared_ptr<ConsentSync>& sync) {
  sync->in_flight = true;
  ++sync->attempt;
  HttpRequest req;
  req.method = "PUT";
  req.url = BaseUrl(config_) + kConsentPath;
  req.headers = {{kPublishableKeyHeader, config_.publishable_key}, {"Content-Type", "application/json"}};
  req.body = sync->body;
  std::weak_ptr<bool> alive = alive_;
  d_.http.Send(std::move(req), [this, alive, sync](HttpResponse r) {
    if (alive.expired()) return;
    sync->in_flight = false;
    auto remove = [&] {
      consent_syncs_.erase(std::remove(consent_syncs_.begin(), consent_syncs_.end(), sync), consent_syncs_.end());
      consent_sync_store_->Remove(sync->file);
    };
    if (r.status >= 200 && r.status < 300) {
      remove();
      return;
    }
    const bool no_response = r.network_error || r.status == 0;
    if (no_response || r.status == 408 || r.status == 429 || r.status >= 500) {
      // Transient: keep the record and retry, for as long as the app runs and then at the next launch.
      // Retry-After wins (capped at an hour); otherwise 1 s doubling to 5 min, +-25%.
      const long long secs = ParseRetryAfterSeconds(r.retry_after);
      std::chrono::milliseconds delay;
      if (secs >= 0) {
        delay = std::chrono::seconds(std::min(secs, 3600LL));
      } else {
        const int shift = std::min(sync->attempt - 1, 20);
        delay = Jittered(std::chrono::seconds(std::min<long long>(1LL << shift, kMaxConsentRetryDelaySeconds)), jitter_());
      }
      sync->next_at = d_.clock.NowUtc() + delay;
      if (sync->attempt == 1) {  // once, not on every retry
        NotifyError(ErrorCode::kConsentSyncFailed, no_response
                                                       ? "Consent sync failed, will retry: " + r.error
                                                       : "Consent sync failed with status " + std::to_string(r.status) + ", will retry");
      }
    } else {
      remove();
      NotifyError(ErrorCode::kConsentSyncFailed, "Consent sync failed with status " + std::to_string(r.status));
    }
  });
}

void Client::Flush(std::function<void(const FlushResult&)> done) {
  if (!initialized_) {
    if (done) done(FlushResult{false, "Audience is not initialised"});
    return;
  }
  if (done) flush_waiters_.push_back(std::move(done));
  queue_->DrainToDisk();
  if (flushing_) return;
  flushing_ = true;
  flush_result_ = FlushResult{};
  RunFlush();
}

void Client::RunFlush() {
  if (!flushing_ || in_flight_) return;  // an in-flight send resumes this when it completes
  if (transport_->InBackoffWindow()) {
    // A failed send keeps its events and waits out the backoff, so whatever is still queued did not go out.
    if (flush_result_.ok && queue_->DiskCount() > 0) {
      flush_result_.ok = false;
      flush_result_.message = last_send_error_.empty() ? "Sending is paused after a failed attempt. The events stay queued and are retried."
                                                       : last_send_error_;
    }
    FinishFlush();
    return;
  }
  SendNext();
}

void Client::FinishFlush() {
  flushing_ = false;
  const FlushResult result = flush_result_;
  auto waiters = std::move(flush_waiters_);
  flush_waiters_.clear();
  for (auto& w : waiters) w(result);
}

void Client::OnTransportError(const AudienceError& error) {
  last_send_error_ = error.message;
  if (flushing_ && flush_result_.ok) {
    flush_result_.ok = false;
    flush_result_.message = error.message;
  }
  if (const auto cb = config_.on_error) cb(error);
}

void Client::SendNext() {
  last_send_error_.clear();
  in_flight_ = true;
  std::weak_ptr<bool> alive = alive_;
  transport_->SendBatch(kDefaultFlushSize, [this, alive](bool consumed) {
    if (alive.expired()) return;  // the error callback shut the SDK down
    in_flight_ = false;
    more_pending_ = consumed && queue_->DiskCount() > 0;
    if (!flushing_) return;
    if (consumed) {
      RunFlush();
    } else {
      FinishFlush();
    }
  });
}

void Client::Tick() {
  if (!initialized_) return;
  if (launch_pending_ && (d_.clock.NowUtc() >= launch_deadline_ || config_.attribution->AttStatus() != 0)) EnqueueGameLaunch();
  if (session_) session_->Tick();
  TickConsentSync();
  if (!initialized_) return;  // the error callback of a failed consent send may have shut the SDK down
  const auto now = d_.clock.NowUtc();
  const auto interval = std::chrono::seconds(config_.flush_interval_seconds);
  if (queue_->ShouldDrain() || now - last_drain_ >= interval) {
    queue_->DrainToDisk();
    last_drain_ = now;
  }
  if (!in_flight_ && !flushing_ && !transport_->InBackoffWindow() && (more_pending_ || now >= next_send_)) {
    next_send_ = now + interval;
    SendNext();
  }
}

void Client::OnPause() {
  if (initialized_ && session_) session_->Pause();
}

void Client::OnBackground() {
  if (!initialized_) return;
  if (session_) session_->Pause();
  Flush();  // drains the memory buffer to disk first, then sends what it can
}

void Client::OnResume() {
  if (initialized_ && session_) session_->Resume();
}

void Client::Shutdown() {
  if (!initialized_) return;
  if (session_) session_->End();  // still initialised, so the gate lets session_end through
  queue_->DrainToDisk();
  initialized_ = false;
  session_.reset();
  transport_.reset();
  queue_.reset();
  identity_->ClearCache();
  identity_.reset();
  env_.reset();
  consent_syncs_.clear();  // the records stay on disk and are resumed by the next Init
  consent_sync_store_.reset();
  consent_store_.reset();
  attribution_.reset();  // the provider it points at belongs to the owner and may be replaced before the next Init
  autocapture_.reset();
  scenes_.ForgetAdditive();  // their loads belong to a run that ended
  pending_autocapture_.clear();
  launch_pending_ = false;
  erasing_ = false;
  user_id_.clear();
  identity_type_.reset();
  in_flight_ = false;
  more_pending_ = false;
  last_send_error_.clear();
  alive_ = std::make_shared<bool>(true);  // invalidates callbacks from the old run
  if (flushing_ && flush_result_.ok) {
    flush_result_ = FlushResult{false, "The SDK was shut down before the send finished. Unsent events are saved and go out at the next start."};
  }
  // Last, so a waiter that calls Init again starts from a clean state.
  FinishFlush();
}

}  // namespace imtbl::audience
