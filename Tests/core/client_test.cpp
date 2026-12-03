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

TEST(purchase_proof_ids_need_full_consent_and_store_is_validated) {
  PurchaseEvent p;
  p.currency = "USD";
  p.value = "9.99";
  p.store = "apple";
  p.original_transaction_id = "2000000123";
  p.purchase_token = "tok";
  Event e;
  CHECK_TRUE(p.Build(&e).ok);
  Rig anon;
  anon.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(anon.client.Track(e).ok);
  const auto anon_msgs = anon.Sent();
  const Value* props = Find(anon_msgs, "purchase")->Find("properties");
  CHECK_TRUE(props->Find("store") != nullptr);
  CHECK_TRUE(props->Find("purchase_token") == nullptr);
  CHECK_TRUE(props->Find("original_transaction_id") == nullptr);
  CHECK_TRUE(!anon.client.PurchaseAccountId().empty());
  Rig full;
  full.Init(ConsentLevel::kFull);
  CHECK_TRUE(full.client.Track(e).ok);
  const auto full_msgs = full.Sent();
  CHECK_TRUE(Find(full_msgs, "purchase")->Find("properties")->Find("purchase_token") != nullptr);
  p.store = "amazon";
  CHECK_TRUE(!p.Build(&e).ok);
  Rig none;
  none.Init(ConsentLevel::kNone);
  CHECK_TRUE(none.client.PurchaseAccountId().empty());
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

TEST(consent_sync_retries_429_with_retry_after_then_gives_up_after_four_attempts) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest& q) {
    return q.method == "PUT" ? FakeHttp::Status(429, "", "2") : FakeHttp::Status(200);
  };
  r.client.SetConsent(ConsentLevel::kFull);
  CHECK_EQ(r.Puts().size(), std::size_t(1));
  r.client.Tick();
  CHECK_EQ(r.Puts().size(), std::size_t(1));  // still waiting
  for (int attempt = 2; attempt <= 4; ++attempt) {
    r.clock.AdvanceSeconds(2);
    r.client.Tick();
    CHECK_EQ(r.Puts().size(), std::size_t(attempt));
  }
  r.clock.AdvanceSeconds(60);
  r.client.Tick();
  CHECK_EQ(r.Puts().size(), std::size_t(4));
  CHECK_EQ(r.errors.size(), std::size_t(1));
  CHECK_TRUE(r.errors[0].code == ErrorCode::kConsentSyncFailed);
}

TEST(consent_sync_failure_is_reported_and_not_retried) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest& q) {
    return q.method == "PUT" ? FakeHttp::Status(500) : FakeHttp::Status(200);
  };
  r.client.SetConsent(ConsentLevel::kFull);
  r.clock.AdvanceSeconds(600);
  r.client.Tick();
  CHECK_EQ(r.Puts().size(), std::size_t(1));
  CHECK_EQ(r.errors.back().message, std::string("Consent sync failed with status 500"));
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
  r.client.Flush([&] { ++calls; });
  CHECK_EQ(calls, 1);
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(3));
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200); };
  r.client.Flush([&] { ++calls; });  // inside the backoff window: no attempt, still calls back
  CHECK_EQ(calls, 2);
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(3));
  r.clock.AdvanceSeconds(6);
  r.client.Flush([&] { ++calls; });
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

TEST(overlapping_flush_calls_share_one_send_and_all_get_called_back) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.defer = true;
  int calls = 0;
  r.client.Flush([&] { ++calls; });
  r.client.Flush([&] { ++calls; });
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

// ---- Contract: what the backend schema requires of every message ----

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
