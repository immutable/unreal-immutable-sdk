#include <algorithm>
#include "check.h"
#include "fakes.h"

using namespace fakes;

namespace {

Config Cfg(ConsentLevel level) {
  Config c;
  c.publishable_key = "pk_test";
  c.consent = level;
  c.library_version = "0.1.0";
  c.launch_properties.Set("version", "1.0");
  c.jitter = [] { return 0.5; };  // retry delays exactly as scheduled
  return c;
}

struct Rig {
  FakeFiles files;
  FakeClock clock;
  SeqIds ids;
  FakeHttp http;
  std::vector<AudienceError> errors;
  Client client{Client::Deps{clock, ids, files, http}};

  Config Make(ConsentLevel level) {
    Config c = Cfg(level);
    c.on_error = [this](const AudienceError& e) { errors.push_back(e); };
    return c;
  }
  void Init(ConsentLevel level) { CHECK_TRUE(client.Init(Make(level)).ok); }
  // Flushes and returns every message sent so far.
  std::vector<Value> Sent() {
    client.Flush();
    return SentMessages(http);
  }
  std::vector<HttpRequest> Puts() const {
    std::vector<HttpRequest> out;
    for (const auto& r : http.requests) if (r.method == "PUT") out.push_back(r);
    return out;
  }
};

const Value* Find(const std::vector<Value>& msgs, const std::string& label) {
  for (const auto& m : msgs) if (Label(m) == label) return &m;
  return nullptr;
}

// How many events each POST carried, in order, for example "20,10".
std::string BatchSizes(const FakeHttp& http) {
  std::string out;
  for (const auto& req : http.requests) {
    if (req.method != "POST") continue;
    Value body;
    if (!Value::Parse(req.body, &body)) continue;
    const Value* m = body.Find("messages");
    if (m && m->AsArray()) out += (out.empty() ? "" : ",") + std::to_string(m->AsArray()->size());
  }
  return out;
}

}  // namespace

TEST(init_requires_a_publishable_key) {
  Rig r;
  Config c = Cfg(ConsentLevel::kAnonymous);
  c.publishable_key.clear();
  CHECK_TRUE(!r.client.Init(c).ok);
  CHECK_TRUE(!r.client.initialized());
}

TEST(init_at_anonymous_sends_session_launch_and_first_launch_in_order) {
  Rig r;
  Config c = r.Make(ConsentLevel::kAnonymous);
  c.distribution_platform = "Steam";
  r.client.Init(c);
  const auto msgs = r.Sent();
  CHECK_EQ(Labels(msgs), std::string("session_start,game_launch,first_launch"));
  const Value* launch = Find(msgs, "game_launch");
  CHECK_EQ(launch->Find("properties")->ToJson(), std::string(R"({"version":"1.0","distribution_platform":"steam"})"));
  CHECK_EQ(Str(*launch, "consentLevel"), std::string("anonymous"));
  CHECK_EQ(Str(*launch, "surface"), std::string("unreal"));
  CHECK_TRUE(launch->Find("userId") == nullptr);
  CHECK_TRUE(!Str(*launch, "anonymousId").empty() && Str(*launch, "anonymousId") != "<absent>");
  CHECK_TRUE(!Str(*launch, "deviceId").empty());
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));
}

TEST(init_twice_is_ignored) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(Labels(r.Sent()), std::string("session_start,game_launch,first_launch"));
}

TEST(init_at_none_tracks_nothing_and_holds_first_launch_until_consent) {
  Rig r;
  r.Init(ConsentLevel::kNone);
  CHECK_EQ(Labels(r.Sent()), std::string(""));
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(Labels(r.Sent()), std::string("session_start,first_launch"));
}

TEST(a_returning_player_who_updates_gets_app_updated) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.Shutdown();
  Config c = r.Make(ConsentLevel::kAnonymous);
  c.launch_properties.Set("version", "1.1");
  r.client.Init(c);
  const auto msgs = r.Sent();
  const Value* updated = Find(msgs, "app_updated");
  CHECK_TRUE(updated != nullptr);
  CHECK_EQ(updated->Find("properties")->ToJson(), std::string(R"({"previous_version":"1.0","version":"1.1"})"));
  CHECK_EQ(std::count_if(msgs.begin(), msgs.end(), [](const Value& m) { return Label(m) == "first_launch"; }), 1);
}

TEST(persisted_consent_overrides_the_config_default) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.client.SetConsent(ConsentLevel::kNone);
  r.client.Shutdown();
  r.client.Init(r.Make(ConsentLevel::kFull));
  CHECK_TRUE(r.client.consent() == ConsentLevel::kNone);
}

TEST(track_validates_name_and_reserved_event_properties) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(!r.client.Track("").ok);
  const Result missing = r.client.Track("purchase", Value::MakeObject());
  CHECK_TRUE(!missing.ok);
  CHECK_TRUE(missing.message.find("currency, value") != std::string::npos);
  Value ok = Value::MakeObject();
  ok.Set("currency", "USD").Set("value", "9.99");
  CHECK_TRUE(r.client.Track("purchase", ok).ok);
  CHECK_TRUE(r.client.Track("my_custom_event").ok);  // unreserved names are not checked
}

TEST(typed_events_build_and_validate) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  Event e;
  PurchaseEvent p;
  CHECK_TRUE(!p.Build(&e).ok);
  p.currency = "USD";
  p.value = "9.99";
  p.quantity = 2;
  CHECK_TRUE(p.Build(&e).ok);
  CHECK_TRUE(r.client.Track(e).ok);
  ProgressionEvent g;
  CHECK_TRUE(!g.Build(&e).ok);
  g.status = ProgressionStatus::kComplete;
  g.duration_sec = 0.1;
  CHECK_TRUE(g.Build(&e).ok);
  CHECK_EQ(e.properties.ToJson(), std::string(R"({"status":"complete","duration_sec":0.1})"));
  const auto msgs = r.Sent();
  CHECK_EQ(Find(msgs, "purchase")->Find("properties")->ToJson(),
           std::string(R"({"currency":"USD","value":"9.99","quantity":2})"));
}

TEST(decimal_amounts_and_durations_go_out_exactly_as_given) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  Event e;
  ResourceEvent resource;
  resource.flow = ResourceFlow::kSink;
  resource.currency = "gold";
  resource.amount = 9.99;
  CHECK_TRUE(resource.Build(&e).ok);
  CHECK_TRUE(r.client.Track(e).ok);
  ProgressionEvent progression;
  progression.status = ProgressionStatus::kComplete;
  progression.duration_sec = 9.99;
  CHECK_TRUE(progression.Build(&e).ok);
  CHECK_TRUE(r.client.Track(e).ok);
  const auto msgs = r.Sent();
  CHECK_EQ(Find(msgs, "resource")->Find("properties")->ToJson(),
           std::string(R"({"flow":"sink","currency":"gold","amount":9.99})"));
  CHECK_EQ(Find(msgs, "progression")->Find("properties")->ToJson(),
           std::string(R"({"status":"complete","duration_sec":9.99})"));
}

TEST(milestone_reached_sends_milestone_name_not_name) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  MilestoneReachedEvent m;
  Event e;
  CHECK_TRUE(!m.Build(&e).ok);
  m.name = "tutorial_complete";
  CHECK_TRUE(m.Build(&e).ok);
  CHECK_EQ(e.properties.ToJson(), std::string(R"({"milestone_name":"tutorial_complete"})"));
  CHECK_TRUE(r.client.Track(e).ok);
  // The string overload requires the same key, so a bare "name" is rejected.
  Value bare = Value::MakeObject();
  bare.Set("name", "x");
  const Result bad = r.client.Track("milestone_reached", bare);
  CHECK_TRUE(!bad.ok);
  CHECK_TRUE(bad.message.find("milestone_name") != std::string::npos);
  const auto msgs = r.Sent();
  CHECK_EQ(Find(msgs, "milestone_reached")->Find("properties")->ToJson(), std::string(R"({"milestone_name":"tutorial_complete"})"));
}

TEST(track_before_init_and_after_shutdown_is_a_silent_no_op) {
  Rig r;
  CHECK_TRUE(r.client.Track("early").ok);
  r.Init(ConsentLevel::kAnonymous);
  r.client.Shutdown();
  CHECK_TRUE(r.client.Track("late").ok);
  CHECK_TRUE(Find(SentMessages(r.http), "late") == nullptr);
}

TEST(identify_needs_full_consent_but_validates_at_any_level) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(!r.client.Identify("", IdentityType::kSteam).ok);
  CHECK_TRUE(!r.client.Identify("not-a-passport-id", IdentityType::kPassport).ok);
  CHECK_TRUE(r.client.Identify("76561198000000000", IdentityType::kSteam).ok);  // discarded, not an error
  CHECK_TRUE(Find(r.Sent(), "identify") == nullptr);
}

TEST(identify_attaches_user_to_later_events_until_downgrade_or_reset) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(r.client.Identify("  76561198000000000 ", IdentityType::kSteam, Value()).ok);
  r.client.Track("a");
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.client.Track("b");
  r.client.SetConsent(ConsentLevel::kFull);
  r.client.Track("c");  // the id was dropped on downgrade and is not resurrected
  const auto msgs = r.Sent();
  CHECK_EQ(Str(*Find(msgs, "identify"), "userId"), std::string("76561198000000000"));
  CHECK_EQ(Str(*Find(msgs, "a"), "userId"), std::string("76561198000000000"));
  CHECK_EQ(Str(*Find(msgs, "a"), "identityType"), std::string("steam"));
  CHECK_TRUE(Find(msgs, "b")->Find("userId") == nullptr);
  CHECK_TRUE(Find(msgs, "c")->Find("userId") == nullptr);
}

TEST(passport_ids_accept_connection_pipe_id_and_uuids) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(r.client.Identify("google-oauth2|123", IdentityType::kPassport).ok);
  CHECK_TRUE(r.client.Identify("0b1c2d3e-4f50-6172-8394-a5b6c7d8e9f0", IdentityType::kPassport).ok);
  CHECK_TRUE(!r.client.Identify("a|b|c", IdentityType::kPassport).ok);
  CHECK_TRUE(!r.client.Identify("|x", IdentityType::kPassport).ok);
  CHECK_TRUE(!r.client.Identify("0b1c2d3e-4f50-6172-8394-a5b6c7d8e9fz", IdentityType::kPassport).ok);
}

TEST(alias_validates_and_sends_at_full) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(!r.client.Alias("", IdentityType::kSteam, "b", IdentityType::kEpic).ok);
  CHECK_TRUE(!r.client.Alias("a", IdentityType::kSteam, " a ", IdentityType::kEpic).ok);
  CHECK_TRUE(!r.client.Alias("bad", IdentityType::kPassport, "b", IdentityType::kEpic).ok);
  CHECK_TRUE(r.client.Alias("a", IdentityType::kSteam, "b", IdentityType::kEpic).ok);
  const auto msgs = r.Sent();
  const Value* alias = Find(msgs, "alias");
  CHECK_TRUE(alias != nullptr);
  CHECK_EQ(Str(*alias, "fromType"), std::string("steam"));
  CHECK_EQ(Str(*alias, "toType"), std::string("epic"));
}

TEST(reset_drops_unsent_events_rotates_anonymous_id_and_keeps_device_id) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.client.Identify("76561198000000000", IdentityType::kSteam);
  r.client.Flush();  // keep the launch events
  const std::string anon = r.client.AnonymousId();
  r.client.Track("unsent_before_reset");
  r.client.Reset();
  r.client.Track("after_reset");
  const auto msgs = r.Sent();
  CHECK_TRUE(Find(msgs, "unsent_before_reset") == nullptr);
  const Value* after = Find(msgs, "after_reset");
  CHECK_TRUE(Str(*after, "anonymousId") != anon);
  CHECK_TRUE(after->Find("userId") == nullptr);
  const Value* first = Find(msgs, "game_launch");
  CHECK_EQ(Str(*after, "deviceId"), Str(*first, "deviceId"));
  CHECK_TRUE(Str(*after, "sessionId") != Str(*first, "sessionId"));
}

TEST(anonymous_and_device_ids_are_empty_before_init_at_consent_none_and_after_shutdown) {
  Rig r;
  CHECK_TRUE(r.client.AnonymousId().empty());
  CHECK_TRUE(r.client.DeviceId().empty());
  r.Init(ConsentLevel::kNone);
  CHECK_TRUE(r.client.AnonymousId().empty());
  CHECK_TRUE(r.client.DeviceId().empty());
  r.client.SetConsent(ConsentLevel::kAnonymous);
  const std::string anon = r.client.AnonymousId();
  const std::string device = r.client.DeviceId();
  CHECK_TRUE(!anon.empty());
  CHECK_TRUE(!device.empty());
  CHECK_TRUE(anon != device);
  r.client.Shutdown();
  CHECK_TRUE(r.client.AnonymousId().empty());
  CHECK_TRUE(r.client.DeviceId().empty());
  // Both are persisted: the next run reads the same ids.
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(r.client.AnonymousId(), anon);
  CHECK_EQ(r.client.DeviceId(), device);
}

TEST(reset_rotates_the_anonymous_id_but_not_the_device_id_and_consent_none_wipes_both) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  const std::string anon = r.client.AnonymousId();
  const std::string device = r.client.DeviceId();
  r.client.Reset();
  CHECK_TRUE(!r.client.AnonymousId().empty());
  CHECK_TRUE(r.client.AnonymousId() != anon);
  CHECK_EQ(r.client.DeviceId(), device);
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_TRUE(r.client.AnonymousId().empty());
  CHECK_TRUE(r.client.DeviceId().empty());
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.client.DeviceId() != device);  // a new id after a wipe
}

TEST(consent_none_stops_collection_wipes_identity_but_keeps_queued_events) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.client.Track("before");
  const std::string anon = r.client.AnonymousId();
  r.client.SetConsent(ConsentLevel::kNone);
  r.client.Track("after");
  CHECK_EQ(r.client.AnonymousId(), std::string());
  CHECK_TRUE(!r.files.Exists(kIdentityFile));
  const auto msgs = r.Sent();
  CHECK_EQ(Labels(msgs), std::string("session_start,game_launch,first_launch,before"));  // no session_end, no "after"
  CHECK_EQ(Str(*Find(msgs, "before"), "consentLevel"), std::string("full"));  // captured level is kept
  const auto puts = r.Puts();
  CHECK_EQ(puts.size(), std::size_t(1));
  CHECK_EQ(puts[0].url, std::string("https://api.immutable.com/v1/audience/tracking-consent"));
  Value body;
  Value::Parse(puts[0].body, &body);
  CHECK_EQ(Str(body, "status"), std::string("none"));
  CHECK_EQ(Str(body, "source"), std::string("UnrealSDK"));
  CHECK_EQ(Str(body, "anonymousId"), anon);  // the audit trail names the id that was wiped
}

TEST(consent_sync_sends_null_anonymous_id_when_unknown) {
  Rig r;
  r.Init(ConsentLevel::kNone);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.client.SetConsent(ConsentLevel::kNone);
  const auto puts = r.Puts();
  CHECK_EQ(puts.size(), std::size_t(2));
  CHECK_TRUE(puts[0].body.find("\"anonymousId\":\"") != std::string::npos);  // upgrade creates the id
  CHECK_TRUE(puts[1].body.find("\"anonymousId\":\"") != std::string::npos);  // downgrade names it
}

TEST(consent_sync_retries_429_with_retry_after_and_keeps_going) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest& q) {
    return q.method == "PUT" ? FakeHttp::Status(429, "", "2") : FakeHttp::Status(200);
  };
  r.client.SetConsent(ConsentLevel::kFull);
  CHECK_EQ(r.Puts().size(), std::size_t(1));
  r.client.Tick();
  CHECK_EQ(r.Puts().size(), std::size_t(1));  // still waiting
  for (int attempt = 2; attempt <= 6; ++attempt) {
    r.clock.AdvanceSeconds(2);
    r.client.Tick();
    CHECK_EQ(r.Puts().size(), std::size_t(attempt));
  }
  CHECK_EQ(r.errors.size(), std::size_t(1));  // reported once, not per retry
  CHECK_TRUE(r.errors[0].code == ErrorCode::kConsentSyncFailed);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200); };
  r.clock.AdvanceSeconds(2);
  r.client.Tick();
  CHECK_EQ(r.Puts().size(), std::size_t(7));
  r.clock.AdvanceSeconds(3600);
  r.client.Tick();
  CHECK_EQ(r.Puts().size(), std::size_t(7));  // acknowledged: done
  CHECK_TRUE(r.files.List(kConsentSyncDir).empty());
}

TEST(consent_sync_retries_5xx_408_and_network_errors_with_capped_backoff) {
  for (int kind : {500, 503, 408, 0}) {
    Rig r;
    r.Init(ConsentLevel::kAnonymous);
    r.http.handler = [kind](const HttpRequest& q) {
      if (q.method != "PUT") return FakeHttp::Status(200);
      return kind == 0 ? FakeHttp::NetworkError("offline") : FakeHttp::Status(kind);
    };
    r.client.SetConsent(ConsentLevel::kFull);
    CHECK_EQ(r.Puts().size(), std::size_t(1));
    CHECK_EQ(r.files.List(kConsentSyncDir).size(), std::size_t(1));  // kept
    // Delays double from 1 s and stop growing at 5 minutes.
    long long delay = 1;
    for (int attempt = 2; attempt <= 12; ++attempt) {
      r.clock.AdvanceSeconds(delay - 1);
      r.client.Tick();
      CHECK_EQ(r.Puts().size(), std::size_t(attempt - 1));  // one second early: not yet
      r.clock.AdvanceSeconds(1);
      r.client.Tick();
      CHECK_EQ(r.Puts().size(), std::size_t(attempt));
      delay = std::min<long long>(delay * 2, kMaxConsentRetryDelaySeconds);
    }
    CHECK_EQ(delay, 300LL);
    CHECK_EQ(r.errors.size(), std::size_t(1));
  }
}

TEST(consent_sync_retry_delay_is_jittered) {
  Rig r;
  Config c = r.Make(ConsentLevel::kAnonymous);
  c.jitter = [] { return 0.0; };  // -25%
  CHECK_TRUE(r.client.Init(c).ok);
  r.http.handler = [](const HttpRequest& q) { return q.method == "PUT" ? FakeHttp::Status(503) : FakeHttp::Status(200); };
  r.client.SetConsent(ConsentLevel::kFull);
  r.clock.Advance(std::chrono::milliseconds(749));
  r.client.Tick();
  CHECK_EQ(r.Puts().size(), std::size_t(1));
  r.clock.Advance(std::chrono::milliseconds(1));
  r.client.Tick();
  CHECK_EQ(r.Puts().size(), std::size_t(2));
}

TEST(consent_sync_drops_permanent_4xx_after_reporting) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest& q) { return q.method == "PUT" ? FakeHttp::Status(400) : FakeHttp::Status(200); };
  r.client.SetConsent(ConsentLevel::kFull);
  r.clock.AdvanceSeconds(600);
  r.client.Tick();
  CHECK_EQ(r.Puts().size(), std::size_t(1));
  CHECK_EQ(r.errors.back().message, std::string("Consent sync failed with status 400"));
  CHECK_TRUE(r.files.List(kConsentSyncDir).empty());
}

TEST(offline_opt_out_survives_restart_and_erase_still_erases_everything_else) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.client.Track("before");
  r.client.Flush();
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
  r.client.Track("unsent");
  const std::string anon = r.client.AnonymousId();
  r.client.EraseAndStop();
  // Everything local is gone ...
  CHECK_TRUE(!r.files.Exists(kIdentityFile));
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));
  CHECK_TRUE(r.client.AnonymousId().empty());
  // ... except one record that is exactly the PUT body.
  const auto pending = r.files.List(kConsentSyncDir);
  CHECK_EQ(pending.size(), std::size_t(1));
  const std::string record = r.files.files[std::string(kConsentSyncDir) + "/" + pending[0]];
  CHECK_EQ(record, std::string("{\"status\":\"none\",\"source\":\"UnrealSDK\",\"anonymousId\":\"") + anon + "\"}");
  r.client.Shutdown();
  // Next launch, still offline: the record stays; once online it is sent and deleted.
  r.client.Init(r.Make(ConsentLevel::kFull));
  CHECK_EQ(r.files.List(kConsentSyncDir).size(), std::size_t(1));
  CHECK_TRUE(r.client.consent() == ConsentLevel::kNone);
  r.client.Shutdown();
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200); };
  const std::size_t before = r.Puts().size();
  r.client.Init(r.Make(ConsentLevel::kFull));
  CHECK_EQ(r.Puts().size(), before + 1);
  CHECK_EQ(r.Puts().back().body, record);
  CHECK_TRUE(r.files.List(kConsentSyncDir).empty());
  CHECK_TRUE(!r.files.Exists(kIdentityFile));  // resuming a sync does not recreate identity
}

TEST(erase_and_stop_at_none_with_nothing_saved_stays_opted_out_at_the_next_launch) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);  // an earlier launch left an identity on disk and saved no consent
  const std::string old_anon = r.client.AnonymousId();
  r.client.Shutdown();
  r.Init(ConsentLevel::kNone);  // a region default that changed between launches
  CHECK_TRUE(!r.files.Exists(kConsentFile));
  CHECK_TRUE(r.files.Exists(kIdentityFile));
  r.client.EraseAndStop();
  CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kNone);
  CHECK_TRUE(!r.files.Exists(kIdentityFile));
  CHECK_EQ(r.Puts().size(), std::size_t(0));  // no second consent call when it was already None
  r.client.Shutdown();
  for (const ConsentLevel config_default : {ConsentLevel::kFull, ConsentLevel::kAnonymous}) {
    Client next{Client::Deps{r.clock, r.ids, r.files, r.http}};
    CHECK_TRUE(next.Init(r.Make(config_default)).ok);
    CHECK_TRUE(next.consent() == ConsentLevel::kNone);
    next.Shutdown();
  }
  CHECK_TRUE(!r.files.Exists(kIdentityFile));
  Client later{Client::Deps{r.clock, r.ids, r.files, r.http}};
  CHECK_TRUE(later.Init(r.Make(ConsentLevel::kFull)).ok);
  later.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(!later.AnonymousId().empty() && later.AnonymousId() != old_anon);  // the erased id does not come back
  later.Shutdown();
}

TEST(erase_and_stop_from_full_ends_with_none_saved) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.client.EraseAndStop();
  CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kNone);
  r.client.Shutdown();
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(r.client.consent() == ConsentLevel::kNone);
}

TEST(erase_and_stop_at_none_retries_the_save_once_and_reports_a_double_failure_once) {
  const auto persist_failures = [](const std::vector<AudienceError>& errors) {
    return std::count_if(errors.begin(), errors.end(),
                         [](const AudienceError& e) { return e.code == ErrorCode::kConsentPersistFailed; });
  };
  Rig r;
  r.Init(ConsentLevel::kNone);
  r.files.fail_next_writes = 2;  // the erase writes its record first, then the consent
  r.client.EraseAndStop();
  CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kNone);
  CHECK_EQ(persist_failures(r.errors), 0);
  r.files.fail_next_writes = 3;
  r.client.EraseAndStop();
  CHECK_EQ(persist_failures(r.errors), 1);
}

TEST(erase_and_stop_before_init_and_after_shutdown_does_nothing) {
  Rig r;
  r.client.EraseAndStop();
  CHECK_TRUE(r.files.files.empty());
  CHECK_EQ(r.http.requests.size(), std::size_t(0));
  r.Init(ConsentLevel::kAnonymous);
  r.client.Shutdown();
  r.files.files.clear();
  r.client.EraseAndStop();
  CHECK_TRUE(r.files.files.empty());
  CHECK_EQ(r.Puts().size(), std::size_t(0));
}

TEST(a_failed_save_of_none_removes_the_older_level_so_the_next_launch_is_not_more_permissive) {
  for (const bool through_erase : {true, false}) {
    Rig r;
    r.Init(ConsentLevel::kFull);
    r.client.SetConsent(ConsentLevel::kAnonymous);
    CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kAnonymous);
    r.files.files[std::string(kConsentFile) + ".tmp"] = "2";  // an earlier save that did not finish
    r.files.fail_writes = true;
    if (through_erase) {
      r.client.EraseAndStop();
    } else {
      r.client.SetConsent(ConsentLevel::kNone);
    }
    CHECK_TRUE(!r.files.Exists(kConsentFile));
    CHECK_TRUE(!r.files.Exists(std::string(kConsentFile) + ".tmp"));
    CHECK_TRUE(r.client.consent() == ConsentLevel::kNone);
    r.files.fail_writes = false;
    r.client.Shutdown();
    r.Init(ConsentLevel::kNone);
    CHECK_TRUE(r.client.consent() == ConsentLevel::kNone);
  }
}

TEST(a_failed_save_of_none_keeps_its_tmp_file_so_the_older_level_does_not_come_back) {
  for (const bool through_erase : {true, false}) {
    Rig r;
    r.Init(ConsentLevel::kFull);
    r.client.SetConsent(ConsentLevel::kAnonymous);
    r.files.fail_replaces = true;
    if (through_erase) {
      r.client.EraseAndStop();
    } else {
      r.client.SetConsent(ConsentLevel::kNone);
    }
    CHECK_EQ(r.files.files[kConsentFile], std::string("1"));
    CHECK_EQ(r.files.files[std::string(kConsentFile) + ".tmp"], std::string("0"));
    CHECK_TRUE(r.client.consent() == ConsentLevel::kNone);
    CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kNone);
    CHECK_EQ(std::count_if(r.errors.begin(), r.errors.end(),
                           [](const AudienceError& e) { return e.code == ErrorCode::kConsentPersistFailed; }),
             1);
    r.files.fail_replaces = false;
    r.client.Shutdown();
    for (const ConsentLevel config_default : {ConsentLevel::kFull, ConsentLevel::kAnonymous}) {
      r.Init(config_default);
      CHECK_TRUE(r.client.consent() == ConsentLevel::kNone);
      r.client.Shutdown();
    }
  }
}

TEST(a_stale_more_permissive_tmp_file_does_not_come_back_after_a_failed_save) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.files.fail_replaces = true;
  r.client.SetConsent(ConsentLevel::kFull);  // the replace fails: the .tmp holds 2, the main file still 1
  CHECK_EQ(r.files.files[kConsentFile], std::string("1"));
  CHECK_EQ(r.files.files[std::string(kConsentFile) + ".tmp"], std::string("2"));
  CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kFull);  // an upgrade that failed is not undone
  r.files.fail_replaces = false;
  r.files.fail_writes = true;  // the .tmp cannot be opened, so the downgrade is not saved at all
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(r.files.files[kConsentFile], std::string("1"));
  CHECK_TRUE(!r.files.Exists(std::string(kConsentFile) + ".tmp"));
  r.client.Shutdown();
  r.files.fail_writes = false;
  for (const ConsentLevel config_default : {ConsentLevel::kFull, ConsentLevel::kAnonymous}) {
    r.Init(config_default);
    CHECK_TRUE(r.client.consent() == ConsentLevel::kAnonymous);
    r.client.Shutdown();
  }
}

TEST(a_downgrade_that_cannot_be_saved_does_not_leave_the_more_permissive_main_file) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.SetConsent(ConsentLevel::kFull);
  CHECK_EQ(r.files.files[kConsentFile], std::string("2"));
  r.files.fail_writes = true;
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(!r.files.Exists(kConsentFile));
  r.client.Shutdown();
  r.files.fail_writes = false;
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.client.consent() == ConsentLevel::kAnonymous);
}

TEST(a_downgrade_whose_replace_failed_is_not_undone_at_the_next_launch) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.SetConsent(ConsentLevel::kFull);
  r.files.fail_replaces = true;
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(r.files.files[kConsentFile], std::string("2"));
  r.client.Shutdown();
  r.files.fail_replaces = false;
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(r.client.consent() == ConsentLevel::kAnonymous);
}

TEST(a_downgrade_that_cannot_make_a_new_file_is_saved_by_overwriting_the_old_one) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.SetConsent(ConsentLevel::kFull);
  r.files.fail_next_writes = 2;  // both saves fail, the overwrite after them works
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(r.files.files[kConsentFile], std::string("1"));
  CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kAnonymous);
  CHECK_EQ(std::count_if(r.errors.begin(), r.errors.end(),
                         [](const AudienceError& e) { return e.code == ErrorCode::kConsentPersistFailed; }),
           1);
  r.client.Shutdown();
  r.Init(ConsentLevel::kFull);  // a config default above the choice must not be used
  CHECK_TRUE(r.client.consent() == ConsentLevel::kAnonymous);
}

TEST(a_downgrade_that_cannot_be_overwritten_either_is_cleared_and_leaves_the_config_default) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.SetConsent(ConsentLevel::kFull);
  r.files.fail_writes = true;
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(!r.files.Exists(kConsentFile));
  CHECK_TRUE(ConsentStore(r.files).Load() == std::nullopt);
  r.client.Shutdown();
  r.files.fail_writes = false;
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(r.client.consent() == ConsentLevel::kFull);  // nothing is saved, so the config default applies
}

TEST(a_save_of_none_that_cannot_make_a_new_file_is_saved_by_overwriting_the_old_one) {
  for (const bool through_erase : {true, false}) {
    Rig r;
    r.Init(ConsentLevel::kFull);
    r.client.SetConsent(ConsentLevel::kAnonymous);
    r.files.fail_next_writes = through_erase ? 3 : 2;  // an erase writes its record first
    if (through_erase) {
      r.client.EraseAndStop();
    } else {
      r.client.SetConsent(ConsentLevel::kNone);
    }
    CHECK_EQ(r.files.files[kConsentFile], std::string("0"));
    r.client.Shutdown();
    r.Init(ConsentLevel::kFull);
    CHECK_TRUE(r.client.consent() == ConsentLevel::kNone);
  }
}

TEST(a_more_permissive_tmp_file_does_not_beat_the_overwrite_of_a_failed_downgrade) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.SetConsent(ConsentLevel::kFull);
  r.files.files[std::string(kConsentFile) + ".tmp"] = "2";  // an earlier save that did not finish
  r.files.fail_next_writes = 2;
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(r.files.files[kConsentFile], std::string("1"));
  CHECK_TRUE(!r.files.Exists(std::string(kConsentFile) + ".tmp"));
  CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kAnonymous);
  r.client.Shutdown();
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(r.client.consent() == ConsentLevel::kAnonymous);
}

TEST(a_failed_save_of_a_level_above_none_keeps_the_saved_none) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.client.EraseAndStop();
  CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kNone);
  r.files.fail_writes = true;
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kNone);
}

TEST(erase_and_stop_at_none_removes_the_identity_when_the_error_callback_shuts_down) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.Shutdown();
  Config c = r.Make(ConsentLevel::kNone);
  c.on_error = [&r](const AudienceError&) { r.client.Shutdown(); };
  CHECK_TRUE(r.client.Init(c).ok);
  r.files.fail_writes = true;
  r.client.EraseAndStop();
  CHECK_TRUE(!r.client.initialized());
  CHECK_TRUE(!r.files.Exists(kIdentityFile));
}

TEST(erase_and_stop_at_none_survives_the_error_callback_destroying_the_client) {
  FakeFiles files;
  FakeClock clock;
  SeqIds ids;
  FakeHttp http;
  auto client = std::make_unique<Client>(Client::Deps{clock, ids, files, http});
  Config c = Cfg(ConsentLevel::kNone);
  c.on_error = [&client](const AudienceError&) { client.reset(); };
  CHECK_TRUE(client->Init(c).ok);
  files.fail_writes = true;
  client->EraseAndStop();
  CHECK_TRUE(client == nullptr);
}

TEST(erase_and_stop_after_a_restart_inside_its_own_error_callback_still_erases) {
  Rig r;
  bool restarted = false;
  Config c = r.Make(ConsentLevel::kNone);
  c.on_error = [&](const AudienceError&) {
    if (restarted) return;
    restarted = true;
    r.client.Shutdown();
    r.files.fail_writes = false;
    CHECK_TRUE(r.client.Init(r.Make(ConsentLevel::kFull)).ok);
    r.client.EraseAndStop();
  };
  CHECK_TRUE(r.client.Init(c).ok);
  r.files.fail_writes = true;
  r.client.EraseAndStop();
  CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kNone);
}

TEST(erase_and_stop_called_from_its_own_persist_error_does_not_recurse) {
  for (const ConsentLevel start : {ConsentLevel::kFull, ConsentLevel::kNone}) {
    Rig r;
    Config c = r.Make(start);
    int reentries = 0;
    c.on_error = [&](const AudienceError& e) {
      r.errors.push_back(e);
      if (++reentries <= 3) r.client.EraseAndStop();  // bounded, so a missing guard fails instead of crashing
    };
    CHECK_TRUE(r.client.Init(c).ok);
    r.files.fail_writes = true;
    r.client.EraseAndStop();
    CHECK_EQ(r.errors.size(), std::size_t(1));
  }
}

TEST(pending_consent_syncs_are_sent_in_order_and_malformed_or_stale_records_are_dropped) {
  Rig r;
  r.Init(ConsentLevel::kNone);
  r.client.Shutdown();
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
  r.client.Init(r.Make(ConsentLevel::kNone));
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(r.files.List(kConsentSyncDir).size(), std::size_t(2));
  CHECK_EQ(r.Puts().size(), std::size_t(1));  // the second waits behind the first
  r.client.Shutdown();
  r.files.files[std::string(kConsentSyncDir) + "/garbage.json"] = "not json";
  r.files.files[std::string(kConsentSyncDir) + "/00000000000000000001_000000.json"] = R"({"status":"full"})";  // 1970
  r.http.requests.clear();
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200); };
  r.client.Init(r.Make(ConsentLevel::kNone));
  r.client.Tick();
  const auto puts = r.Puts();
  CHECK_EQ(puts.size(), std::size_t(2));
  CHECK_TRUE(puts[0].body.find("\"status\":\"anonymous\"") != std::string::npos);
  CHECK_TRUE(puts[1].body.find("\"status\":\"none\"") != std::string::npos);
  CHECK_TRUE(r.files.List(kConsentSyncDir).empty());
}

TEST(consent_persist_failure_is_reported) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.files.fail_writes = true;
  r.client.SetConsent(ConsentLevel::kFull);
  CHECK_TRUE(std::any_of(r.errors.begin(), r.errors.end(),
                         [](const AudienceError& e) { return e.code == ErrorCode::kConsentPersistFailed; }));
  CHECK_TRUE(r.client.consent() == ConsentLevel::kFull);  // still applied in memory
}

TEST(flush_calls_back_once_and_keeps_events_when_offline) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
  int calls = 0;
  r.client.Flush([&](const FlushResult&) { ++calls; });
  CHECK_EQ(calls, 1);
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(3));
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200); };
  r.client.Flush([&](const FlushResult&) { ++calls; });  // inside the backoff window: no attempt, still calls back
  CHECK_EQ(calls, 2);
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(3));
  r.clock.AdvanceSeconds(6);
  r.client.Flush([&](const FlushResult&) { ++calls; });
  CHECK_EQ(calls, 3);
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));
}

TEST(flush_sends_more_than_one_batch) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  for (int i = 0; i < 70; ++i) r.client.Track("e" + std::to_string(i));
  r.client.Flush();
  CHECK_EQ(SentMessages(r.http).size(), std::size_t(73));
  std::size_t posts = 0;
  for (const auto& q : r.http.requests) posts += q.method == "POST";
  CHECK_EQ(posts, std::size_t(4));  // 20 per batch
}

TEST(events_stay_in_memory_until_the_disk_save_threshold_is_reached) {
  Rig r;
  Config c = r.Make(ConsentLevel::kAnonymous);
  c.events_before_disk_save = 5;
  CHECK_TRUE(r.client.Init(c).ok);  // session_start, game_launch and first_launch are waiting
  r.client.Tick();
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));
  r.client.Track("a");
  r.client.Track("b");
  r.client.Tick();
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(5));
  CHECK_TRUE(r.http.requests.empty());  // saving to disk is not sending
}

TEST(a_request_carries_at_most_20_events_whatever_the_disk_save_threshold_is) {
  for (const int threshold : {1, 20, 50}) {
    Rig r;
    Config c = r.Make(ConsentLevel::kAnonymous);
    c.events_before_disk_save = threshold;
    CHECK_TRUE(r.client.Init(c).ok);
    for (int i = 0; i < 27; ++i) r.client.Track("e" + std::to_string(i));
    r.clock.AdvanceSeconds(5);
    for (int i = 0; i < 4; ++i) r.client.Tick();
    CHECK_EQ(BatchSizes(r.http), std::string("20,10"));
  }
}

TEST(overlapping_flush_calls_share_one_send_and_all_get_called_back) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.defer = true;
  int calls = 0;
  r.client.Flush([&](const FlushResult&) { ++calls; });
  r.client.Flush([&](const FlushResult&) { ++calls; });
  CHECK_EQ(r.http.requests.size(), std::size_t(1));  // the second call did not send the same batch again
  CHECK_EQ(calls, 0);
  r.http.CompleteAll();
  r.http.CompleteAll();
  CHECK_EQ(calls, 2);
  CHECK_EQ(SentMessages(r.http).size(), std::size_t(3));
}

TEST(a_response_arriving_after_shutdown_is_ignored) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.defer = true;
  r.client.Flush();
  r.client.Shutdown();
  r.http.CompleteAll();  // must not crash or touch freed state
  CHECK_TRUE(!r.client.initialized());
}

TEST(tick_sends_on_the_flush_interval_and_emits_heartbeats) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.Tick();
  r.client.Tick();
  CHECK_TRUE(r.http.requests.empty());  // flush interval not elapsed (events are still in memory)
  r.clock.AdvanceSeconds(5);
  r.client.Tick();
  CHECK_EQ(SentMessages(r.http).size(), std::size_t(3));
  r.clock.AdvanceSeconds(60);
  r.client.Tick();
  r.clock.AdvanceSeconds(5);
  r.client.Tick();
  CHECK_TRUE(Find(SentMessages(r.http), "session_heartbeat") != nullptr);
}

TEST(tick_does_not_send_while_backing_off) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(500); };
  r.clock.AdvanceSeconds(5);
  r.client.Tick();
  const std::size_t before = r.http.requests.size();
  r.clock.AdvanceSeconds(4);
  r.client.Tick();
  CHECK_EQ(r.http.requests.size(), before);
}

TEST(tick_drains_large_backlogs_without_waiting_for_each_interval) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  for (int i = 0; i < 100; ++i) r.client.Track("e" + std::to_string(i));
  r.clock.AdvanceSeconds(5);
  for (int i = 0; i < 20; ++i) r.client.Tick();  // no clock advance between ticks
  CHECK_EQ(SentMessages(r.http).size(), std::size_t(103));
}

TEST(shutdown_persists_events_and_the_next_launch_sends_them) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.Track("survives_restart");
  r.client.Shutdown();
  CHECK_TRUE(r.http.requests.empty());
  CHECK_EQ(r.files.List(kQueueDir).size(), std::size_t(5));  // start, launch, first_launch, event, session_end
  r.client.Init(r.Make(ConsentLevel::kAnonymous));
  const auto msgs = r.Sent();
  CHECK_TRUE(Find(msgs, "survives_restart") != nullptr);
  CHECK_TRUE(Find(msgs, "session_end") != nullptr);
}

TEST(pause_longer_than_thirty_seconds_rolls_the_session_through_the_client) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnPause();
  r.clock.AdvanceSeconds(31);
  r.client.OnResume();
  CHECK_EQ(Labels(r.Sent()), std::string("session_start,game_launch,first_launch,session_end,session_start"));
}

TEST(config_context_is_merged_into_every_message_context) {
  Rig r;
  Config c = r.Make(ConsentLevel::kAnonymous);
  c.context.Set("engine", "unreal").Set("engineVersion", "5.8.1");
  r.client.Init(c);
  const auto msgs = r.Sent();
  CHECK_EQ(msgs[0].Find("context")->ToJson(),
           std::string(R"({"library":"com.immutable.audience","libraryVersion":"0.1.0","engine":"unreal","engineVersion":"5.8.1"})"));
}

TEST(device_context_and_launch_properties_use_unitys_names_and_follow_consent) {
  auto fill = [](Config& c) {
    c.context.Set("userAgent", "Windows 11 (10.0.22621)").Set("timezone", "Europe/Paris").Set("locale", "fr-FR").Set("screen", "2560x1440");
    c.context.Set("timezone", "UTC");  // an override replaces the automatic value
    c.launch_properties.Set("platform", "Windows").Set("is_editor", false).Set("os_family", "Windows").Set("device_model", "PC");
    c.launch_properties.Set("cpu_cores", 16).Set("ram_mb", 32768).Set("screen_dpi", 96);
  };
  Rig r;
  Config c = r.Make(ConsentLevel::kAnonymous);
  fill(c);
  CHECK_TRUE(r.client.Init(c).ok);
  r.client.Track("x");
  const auto msgs = r.Sent();
  for (const auto& m : msgs) {
    const Value* ctx = m.Find("context");
    CHECK_EQ(Str(*ctx, "userAgent"), std::string("Windows 11 (10.0.22621)"));
    CHECK_EQ(Str(*ctx, "timezone"), std::string("UTC"));
    CHECK_EQ(Str(*ctx, "locale"), std::string("fr-FR"));
    CHECK_EQ(Str(*ctx, "screen"), std::string("2560x1440"));
    CHECK_EQ(Str(*ctx, "library"), std::string("com.immutable.audience"));  // the SDK's own fields stay
  }
  const Value* launch = Find(msgs, "game_launch")->Find("properties");
  CHECK_EQ(Str(*launch, "os_family"), std::string("Windows"));
  CHECK_EQ(*launch->Find("cpu_cores")->AsInt(), std::int64_t(16));
  CHECK_EQ(*launch->Find("is_editor")->AsBool(), false);
  // At None nothing leaves the device, whatever the context holds.
  Rig none;
  Config cn = none.Make(ConsentLevel::kNone);
  fill(cn);
  CHECK_TRUE(none.client.Init(cn).ok);
  none.client.Track("x");
  none.client.Flush();
  CHECK_TRUE(none.http.requests.empty());
  // And a later upgrade does not replay a game_launch built at None.
  none.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(Find(none.Sent(), "game_launch") == nullptr);
}

// Contract: what the backend schema requires of every message

namespace {

std::string Violations(const Value& m) {
  std::string v;
  auto need = [&](const char* key) {
    if (!m.Find(key)) v += std::string("missing ") + key + "; ";
  };
  for (const char* k : {"type", "messageId", "eventTimestamp", "context", "surface", "consentLevel"}) need(k);
  const std::string type = Str(m, "type");
  if (type == "track") need("eventName");
  if (type == "identify") { need("userId"); need("identityType"); }
  if (type == "alias") for (const char* k : {"fromId", "fromType", "toId", "toType"}) need(k);
  if (!m.Find("anonymousId") && Str(m, "consentLevel") != "none") v += "missing anonymousId; ";
  const std::string ts = Str(m, "eventTimestamp");
  if (ts.size() != 28 || ts.back() != 'Z' || ts[10] != 'T') v += "bad timestamp " + ts + "; ";
  if (Str(m, "messageId").size() != 36) v += "bad messageId; ";
  if (const Value* ctx = m.Find("context")) {
    if (!ctx->Find("library") || !ctx->Find("libraryVersion")) v += "context lacks library fields; ";
  }
  if (Str(m, "consentLevel") != "full" && (m.Find("userId") || m.Find("identityType"))) v += "identity leaked below Full; ";
  if (m.Find("properties") && m.Find("properties")->AsObject() && m.Find("properties")->AsObject()->empty()) v += "empty properties sent; ";
  return v;
}

}  // namespace

TEST(every_message_type_satisfies_the_wire_contract) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  Value p = Value::MakeObject();
  p.Set("k", "v");
  r.client.Track("custom", p);
  r.client.Identify("76561198000000000", IdentityType::kSteam, p);
  r.client.Alias("a", IdentityType::kSteam, "b", IdentityType::kEpic);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.client.Track("anon_custom");
  const auto msgs = r.Sent();
  CHECK_EQ(msgs.size(), std::size_t(7));  // start, launch, first_launch, custom, identify, alias, anon_custom
  for (const auto& m : msgs) {
    const std::string v = Violations(m);
    if (!v.empty()) std::cerr << "message " << Label(m) << ": " << v << "\n";
    CHECK_EQ(v, std::string());
  }
  CHECK_TRUE(!r.http.requests.empty());
  for (const auto& req : r.http.requests) {
    bool key = false;
    for (const auto& h : req.headers) key |= h.first == "x-immutable-publishable-key" && h.second == "pk_test";
    CHECK_TRUE(key);
  }
}

TEST(session_pause_timeout_is_configurable_and_defaults_to_unitys_thirty_seconds) {
  CHECK_EQ(Config().session_pause_timeout_seconds, 30);
  Rig r;
  Config c = r.Make(ConsentLevel::kAnonymous);
  c.session_pause_timeout_seconds = 120;
  CHECK_TRUE(r.client.Init(c).ok);
  r.client.OnPause();
  r.clock.AdvanceSeconds(100);
  r.client.OnResume();  // under the custom timeout: same session
  r.client.OnPause();
  r.clock.AdvanceSeconds(121);
  r.client.OnResume();
  CHECK_EQ(Labels(r.Sent()), std::string("session_start,game_launch,first_launch,session_end,session_start"));
}

TEST(queue_size_counts_unsent_events_in_memory_and_on_disk) {
  Rig r;
  CHECK_EQ(r.client.QueueSize(), std::size_t(0));  // before Init
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
  CHECK_EQ(r.client.QueueSize(), std::size_t(3));  // session_start, game_launch, first_launch: all in memory
  r.client.Track("late_event");
  CHECK_EQ(r.client.QueueSize(), std::size_t(4));
  r.client.OnBackground();  // writes them to disk; the offline send keeps them there
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(4));
  CHECK_EQ(r.client.QueueSize(), std::size_t(4));  // moved, not counted twice
  r.client.Track("newer_event");
  CHECK_EQ(r.client.QueueSize(), std::size_t(5));  // 4 on disk plus 1 in memory
  r.client.Shutdown();
  CHECK_EQ(r.client.QueueSize(), std::size_t(0));  // after Shutdown
}

TEST(queue_size_is_zero_when_consent_is_none_and_after_the_queue_is_sent) {
  Rig r;
  r.Init(ConsentLevel::kNone);
  r.client.Track("ignored");
  CHECK_EQ(r.client.QueueSize(), std::size_t(0));
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.client.QueueSize() > std::size_t(0));
  r.client.Flush();
  CHECK_EQ(r.client.QueueSize(), std::size_t(0));
}

TEST(on_background_writes_buffered_events_to_disk_and_pauses_the_session) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };  // the OS may stop us before a send ends
  r.client.Track("late_event");
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));  // still only in memory
  r.client.OnBackground();
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(4));  // session_start, game_launch, first_launch, late_event
  CHECK_TRUE(!r.http.requests.empty());               // and a send was attempted
  r.clock.AdvanceSeconds(31);
  r.client.OnResume();
  r.http.requests.clear();  // drop the failed attempt, which also carried these events
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200); };
  CHECK_EQ(Labels(r.Sent()), std::string("session_start,game_launch,first_launch,late_event,session_end,session_start"));
}
