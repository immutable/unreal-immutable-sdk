// Shutdown and re-init, the user getters, the flush result, per-group limits, level events, button clicks and the
// duplicate warning. Names and rules follow the Unity SDK.
#include <algorithm>
#include <cmath>
#include <limits>

#include "ImmutableAudienceCore/Attribution.h"
#include "ImmutableAudienceCore/Autocapture.h"
#include "ImmutableAudienceCore/TypedEvents.h"
#include "check.h"
#include "fakes.h"

using namespace fakes;

namespace {

struct Rig {
  FakeFiles files;
  FakeClock clock;
  SeqIds ids;
  FakeHttp http;
  std::vector<AudienceError> errors;
  std::vector<std::string> warnings;
  Client client{Client::Deps{clock, ids, files, http}};
  std::function<void(Config&)> tweak;

  Config Make(ConsentLevel level) {
    Config c;
    c.publishable_key = "pk_test";
    c.consent = level;
    c.library_version = "0.1.0";
    c.launch_properties.Set("version", "1.0");
    c.jitter = [] { return 0.5; };
    c.on_error = [this](const AudienceError& e) { errors.push_back(e); };
    c.on_warning = [this](const std::string& w) { warnings.push_back(w); };
    if (tweak) tweak(c);
    return c;
  }
  void Init(ConsentLevel level) { CHECK_TRUE(client.Init(Make(level)).ok); }
  std::vector<Value> Sent() {
    client.Flush();
    return SentMessages(http);
  }
  // Messages with this label sent so far.
  std::vector<Value> Of(const std::string& label) {
    std::vector<Value> out;
    for (const Value& m : Sent()) {
      if (Label(m) == label) out.push_back(m);
    }
    return out;
  }
  std::size_t Count(const std::string& label) { return Of(label).size(); }
  std::string Props(const std::string& label, std::size_t index = 0) {
    const auto found = Of(label);
    if (index >= found.size()) return "<none>";
    const Value* p = found[index].Find("properties");
    return p ? p->ToJson() : std::string("<no properties>");
  }
};

struct FakeProvider : IAttributionProvider {
  int att = 3;
  int skan_calls = 0;
  int AttStatus() override { return att; }
  std::optional<std::string> Idfa() override { return std::nullopt; }
  std::optional<GaidInfo> CachedGaid() override { return std::nullopt; }
  std::optional<std::string> InstallReferrer() override { return std::nullopt; }
  bool RegisterSkan() override { ++skan_calls; return true; }
  void ClearAdIds() override {}
};

AutocaptureConfig WithCap(int cap) {
  AutocaptureConfig c;
  c.scenes.max_events_per_session = cap;
  c.button_clicks.max_events_per_session = cap;
  c.button_clicks.enabled = true;
  return c;
}

bool Contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

}  // namespace

// Shutdown and re-init

TEST(shutdown_stops_the_client_and_init_starts_a_new_run) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  const std::string first_session = r.client.SessionId();
  CHECK_TRUE(!first_session.empty());
  r.client.Track("before_shutdown");
  r.client.Shutdown();
  CHECK_TRUE(!r.client.initialized());
  CHECK_TRUE(r.client.SessionId().empty());
  CHECK_TRUE(r.client.AnonymousId().empty());
  CHECK_TRUE(!r.files.List(kQueueDir).empty());  // unsent events are on disk, not lost
  // Nothing runs after Shutdown: no send, no heartbeat, no calls that reach the network.
  const std::size_t requests = r.http.requests.size();
  r.clock.AdvanceSeconds(120);
  r.client.Tick();
  r.client.Flush();
  r.client.Track("after_shutdown");
  CHECK_EQ(r.http.requests.size(), requests);

  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.client.initialized());
  CHECK_TRUE(!r.client.SessionId().empty() && r.client.SessionId() != first_session);
  CHECK_EQ(r.Count("before_shutdown"), std::size_t(1));  // the saved events went out with the new run
  CHECK_EQ(r.Count("after_shutdown"), std::size_t(0));
  CHECK_EQ(r.Count("session_start"), std::size_t(2));
  CHECK_EQ(r.Count("session_end"), std::size_t(1));
  CHECK_EQ(r.Count("game_launch"), std::size_t(2));
  CHECK_EQ(r.Count("first_launch"), std::size_t(1));  // not repeated by a second Init
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));
}

TEST(shutdown_twice_and_init_after_a_failed_init_are_harmless) {
  Rig r;
  r.client.Shutdown();  // before any Init
  Config bad = r.Make(ConsentLevel::kAnonymous);
  bad.publishable_key.clear();
  CHECK_TRUE(!r.client.Init(bad).ok);
  r.Init(ConsentLevel::kAnonymous);
  r.client.Shutdown();
  r.client.Shutdown();
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.client.initialized());
  CHECK_EQ(r.Count("session_start"), std::size_t(2));
}

TEST(a_later_init_can_use_new_settings_and_leaves_nothing_of_the_old_ones) {
  Rig r;
  FakeProvider provider;
  r.tweak = [&](Config& c) {
    c.enable_mobile_attribution = true;
    c.attribution = &provider;
  };
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(Contains(r.Props("game_launch", 0), "att_status"));
  r.client.Shutdown();
  r.tweak = nullptr;  // the second run has no attribution
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(r.Count("game_launch"), std::size_t(2));
  CHECK_TRUE(!Contains(r.Props("game_launch", 1), "att_status"));
  CHECK_EQ(provider.skan_calls, 1);
}

TEST(shutdown_while_game_launch_is_held_for_the_att_answer_leaves_nothing_pending) {
  Rig r;
  FakeProvider provider;
  provider.att = 0;
  r.tweak = [&](Config& c) {
    c.enable_mobile_attribution = true;
    c.attribution = &provider;
    c.att_wait_seconds = 30;
  };
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(r.Count("game_launch"), std::size_t(0));  // held, waiting for the answer
  r.client.Shutdown();
  r.tweak = nullptr;
  r.Init(ConsentLevel::kNone);
  r.client.Tick();  // would reach the old run's provider through a stale pending launch
  CHECK_EQ(r.Count("game_launch"), std::size_t(0));
}

TEST(shutdown_clears_the_user_and_the_next_init_starts_signed_out) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(r.client.Identify("76561198000000000", IdentityType::kSteam).ok);
  CHECK_EQ(r.client.UserId(), std::string("76561198000000000"));
  r.client.Shutdown();
  CHECK_TRUE(r.client.UserId().empty());
  CHECK_TRUE(!r.client.CurrentIdentityType().has_value());
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(r.client.UserId().empty());
  r.client.Track("after_restart");
  const auto sent = r.Of("after_restart");
  CHECK_EQ(sent.size(), std::size_t(1));
  CHECK_TRUE(sent[0].Find("userId") == nullptr);
}

TEST(a_flush_cut_short_by_shutdown_says_so_and_its_callback_can_init_again) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.defer = true;
  int calls = 0;
  FlushResult seen;
  r.client.Flush([&](const FlushResult& result) {
    ++calls;
    seen = result;
    r.http.defer = false;
    r.Init(ConsentLevel::kAnonymous);  // runs after the teardown, so this is a clean start
  });
  r.client.Shutdown();
  CHECK_EQ(calls, 1);
  CHECK_TRUE(!seen.ok);
  CHECK_TRUE(Contains(seen.message, "shut down"));
  CHECK_TRUE(r.client.initialized());
  r.http.CompleteAll();  // the old response arrives late and is ignored
  CHECK_TRUE(r.client.initialized());
}

TEST(shutdown_from_the_flush_callback_is_safe) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.defer = true;
  int calls = 0;
  FlushResult seen;
  r.client.Flush([&](const FlushResult& result) {
    ++calls;
    seen = result;
    r.client.Shutdown();
  });
  r.http.CompleteAll();
  CHECK_EQ(calls, 1);
  CHECK_TRUE(seen.ok);
  CHECK_TRUE(!r.client.initialized());
  CHECK_EQ(SentMessages(r.http).size(), std::size_t(3));  // the best-effort send went out before the stop
}

// UserId and CurrentIdentityType

TEST(user_values_follow_identify_reset_and_consent) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(r.client.UserId().empty());
  CHECK_TRUE(!r.client.CurrentIdentityType().has_value());
  CHECK_TRUE(r.client.Identify("email|abc", IdentityType::kEmail).ok);
  CHECK_EQ(r.client.UserId(), std::string("email|abc"));
  CHECK_TRUE(r.client.CurrentIdentityType() == IdentityType::kEmail);

  CHECK_TRUE(!r.client.Identify("", IdentityType::kSteam).ok);  // a rejected call changes nothing
  CHECK_EQ(r.client.UserId(), std::string("email|abc"));
  CHECK_TRUE(!r.client.Identify("not a passport id", IdentityType::kPassport).ok);
  CHECK_TRUE(r.client.CurrentIdentityType() == IdentityType::kEmail);

  r.client.Reset();
  CHECK_TRUE(r.client.UserId().empty());
  CHECK_TRUE(!r.client.CurrentIdentityType().has_value());

  CHECK_TRUE(r.client.Identify("12345", IdentityType::kSteam).ok);
  CHECK_TRUE(r.client.CurrentIdentityType() == IdentityType::kSteam);
  r.client.SetConsent(ConsentLevel::kAnonymous);  // a downgrade out of Full drops the user
  CHECK_TRUE(r.client.UserId().empty());
  CHECK_TRUE(!r.client.CurrentIdentityType().has_value());
  CHECK_TRUE(r.client.Identify("12345", IdentityType::kSteam).ok);  // discarded below Full
  CHECK_TRUE(r.client.UserId().empty());
}

TEST(user_values_are_empty_before_init_and_at_consent_none) {
  Rig r;
  CHECK_TRUE(r.client.UserId().empty());
  r.Init(ConsentLevel::kNone);
  CHECK_TRUE(r.client.Identify("12345", IdentityType::kSteam).ok);
  CHECK_TRUE(r.client.UserId().empty());
  CHECK_TRUE(!r.client.CurrentIdentityType().has_value());
}

// The flush result

TEST(flush_reports_success_when_everything_was_sent) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  int calls = 0;
  FlushResult seen;
  r.client.Flush([&](const FlushResult& result) {
    ++calls;
    seen = result;
  });
  CHECK_EQ(calls, 1);
  CHECK_TRUE(seen.ok);
  CHECK_TRUE(seen.message.empty());
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));
}

TEST(flush_with_nothing_queued_is_a_success) {
  Rig r;
  r.Init(ConsentLevel::kNone);
  FlushResult seen{false, "unset"};
  r.client.Flush([&](const FlushResult& result) { seen = result; });
  CHECK_TRUE(seen.ok);
}

TEST(flush_before_init_reports_that_the_sdk_is_not_initialised) {
  Rig r;
  FlushResult seen;
  r.client.Flush([&](const FlushResult& result) { seen = result; });
  CHECK_TRUE(!seen.ok);
  CHECK_TRUE(Contains(seen.message, "not initialised"));
}

TEST(flush_reports_the_network_error_and_then_the_pause_and_then_success) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
  FlushResult seen;
  r.client.Flush([&](const FlushResult& result) { seen = result; });
  CHECK_TRUE(!seen.ok);
  CHECK_EQ(seen.message, std::string("offline"));
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(3));

  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200); };
  r.client.Flush([&](const FlushResult& result) { seen = result; });  // inside the backoff window: nothing is tried
  CHECK_TRUE(!seen.ok);
  CHECK_TRUE(!seen.message.empty());
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(3));

  r.clock.AdvanceSeconds(6);
  r.client.Flush([&](const FlushResult& result) { seen = result; });
  CHECK_TRUE(seen.ok);
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));
}

TEST(flush_reports_a_rejected_batch_and_a_server_error) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(400, R"({"message":"bad"})"); };
  FlushResult seen;
  r.client.Flush([&](const FlushResult& result) { seen = result; });
  CHECK_TRUE(!seen.ok);
  CHECK_TRUE(Contains(seen.message, "rejected"));
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));  // a rejected batch is dropped

  r.client.Track("next");
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(503); };
  r.client.Flush([&](const FlushResult& result) { seen = result; });
  CHECK_TRUE(!seen.ok);
  CHECK_TRUE(Contains(seen.message, "503"));
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(1));  // kept for a retry
}

TEST(flush_stopped_by_a_slow_down_response_is_not_reported_as_success) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(429, "", "30"); };
  FlushResult seen;
  r.client.Flush([&](const FlushResult& result) { seen = result; });
  CHECK_TRUE(!seen.ok);
  CHECK_TRUE(!seen.message.empty());
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(3));
}

TEST(a_failed_flush_is_still_reported_on_the_error_callback) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
  r.client.Flush([](const FlushResult&) {});
  CHECK_EQ(r.errors.size(), std::size_t(1));
  CHECK_TRUE(r.errors[0].code == ErrorCode::kNetworkError);
}

TEST(overlapping_flushes_get_the_same_result) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.defer = true;
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
  int failures = 0;
  auto count = [&](const FlushResult& result) { failures += result.ok ? 0 : 1; };
  r.client.Flush(count);
  r.client.Flush(count);
  r.http.CompleteAll();
  CHECK_EQ(failures, 2);
}

TEST(an_error_from_an_earlier_flush_does_not_fail_the_next_one) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(400); };
  r.client.Flush([](const FlushResult&) {});
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200); };
  r.client.Track("later");
  FlushResult seen{false, "unset"};
  r.client.Flush([&](const FlushResult& result) { seen = result; });
  CHECK_TRUE(seen.ok);
}

// The limiter

TEST(group_defaults_match_unity) {
  const AutocaptureConfig c;
  CHECK_TRUE(c.scenes.enabled && c.scenes.max_events_per_session == 50 && c.scenes.session_sample_rate == 1.0);
  CHECK_TRUE(c.first_launch.enabled && c.first_launch.max_events_per_session == 1);
  CHECK_TRUE(c.app_updated.enabled && c.app_updated.max_events_per_session == 1);
  CHECK_TRUE(!c.button_clicks.enabled && c.button_clicks.max_events_per_session == 50);
}

TEST(limiter_admits_up_to_the_cap_then_stops_and_says_so_once_per_session) {
  AutocaptureLimiter limiter(WithCap(2));
  CHECK_TRUE(limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, "s1").allowed);
  CHECK_TRUE(limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, "s1").allowed);
  const auto first = limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, "s1");
  CHECK_TRUE(!first.allowed && first.first_time_limited);
  const auto second = limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, "s1");
  CHECK_TRUE(!second.allowed && !second.first_time_limited);
  // A new session starts a fresh cap.
  CHECK_TRUE(limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, "s2").allowed);
}

TEST(limiter_groups_do_not_share_a_cap) {
  AutocaptureLimiter limiter(WithCap(1));
  CHECK_TRUE(limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, "s").allowed);
  CHECK_TRUE(limiter.TryAdmit(AutocaptureGroup::kButtonClicks, ConsentLevel::kAnonymous, "s").allowed);
  CHECK_TRUE(!limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, "s").allowed);
}

TEST(limiter_switched_off_groups_admit_nothing) {
  AutocaptureConfig c;
  c.scenes.enabled = false;
  AutocaptureLimiter limiter(c);
  CHECK_TRUE(!limiter.IsEnabled(AutocaptureGroup::kScenes));
  CHECK_TRUE(!limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kFull, "s").allowed);
  CHECK_TRUE(!limiter.TryAdmit(AutocaptureGroup::kButtonClicks, ConsentLevel::kFull, "s").allowed);  // off by default
}

TEST(limiter_below_the_minimum_consent_admits_nothing_and_keeps_the_cap) {
  AutocaptureLimiter limiter(WithCap(1));
  CHECK_TRUE(!limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kNone, "s").allowed);
  CHECK_TRUE(limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, "s").allowed);
  CHECK_TRUE(MinimumConsent(AutocaptureGroup::kScenes) != ConsentLevel::kNone);
  CHECK_TRUE(MinimumConsent(AutocaptureGroup::kButtonClicks) != ConsentLevel::kNone);
}

TEST(limiter_clamps_the_cap_and_the_rate) {
  AutocaptureConfig c;
  c.scenes.max_events_per_session = -5;  // 0 or less captures nothing
  c.first_launch.max_events_per_session = 0;
  c.app_updated.session_sample_rate = 7;  // above 1 counts as 1
  c.button_clicks.enabled = true;
  c.button_clicks.session_sample_rate = std::numeric_limits<double>::quiet_NaN();  // counts as 0
  AutocaptureLimiter limiter(c);
  CHECK_TRUE(!limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, "s").allowed);
  CHECK_TRUE(!limiter.TryAdmit(AutocaptureGroup::kFirstLaunch, ConsentLevel::kAnonymous, "s").allowed);
  CHECK_TRUE(limiter.TryAdmit(AutocaptureGroup::kAppUpdated, ConsentLevel::kAnonymous, "s").allowed);
  CHECK_TRUE(!limiter.TryAdmit(AutocaptureGroup::kButtonClicks, ConsentLevel::kAnonymous, "s").allowed);
  AutocaptureConfig negative;
  negative.scenes.session_sample_rate = -1;
  CHECK_TRUE(!AutocaptureLimiter(negative).TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, "s").allowed);
}

TEST(limiter_sampling_is_decided_once_per_session_and_follows_the_rate) {
  AutocaptureConfig c;
  c.scenes.max_events_per_session = 1000000;
  c.scenes.session_sample_rate = 0.3;
  AutocaptureLimiter limiter(c);
  int sampled_in = 0;
  const int sessions = 2000;
  for (int i = 0; i < sessions; ++i) {
    const std::string id = "session-" + std::to_string(i);
    const bool first = limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, id).allowed;
    // The whole session keeps the decision it got first.
    for (int again = 0; again < 3; ++again) {
      CHECK_EQ(limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, id).allowed, first);
    }
    sampled_in += first ? 1 : 0;
  }
  const double share = static_cast<double>(sampled_in) / sessions;
  CHECK_TRUE(share > 0.25 && share < 0.35);
  // The same session id gives the same answer in a new limiter (a restart does not reshuffle).
  AutocaptureLimiter again(c);
  AutocaptureLimiter other(c);
  for (int i = 0; i < 50; ++i) {
    const std::string id = "session-" + std::to_string(i);
    CHECK_EQ(again.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, id).allowed,
             other.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, id).allowed);
  }
  c.scenes.session_sample_rate = 0;
  CHECK_TRUE(!AutocaptureLimiter(c).TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kFull, "any").allowed);
  c.scenes.session_sample_rate = 1;
  CHECK_TRUE(AutocaptureLimiter(c).TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kFull, "any").allowed);
}

// Expected answers worked out from Unity's sampling hash (FNV-1a over the session id, then the group, then a
// finaliser), so a change to the hash or the group order shows up here.
TEST(sampling_gives_the_same_answers_as_unitys_hash_for_fixed_sessions) {
  AutocaptureConfig c;
  c.scenes.session_sample_rate = 0.5;
  c.button_clicks.enabled = true;
  c.button_clicks.session_sample_rate = 0.5;
  const char* const ids[] = {"session-a", "session-b", "session-c", "session-d", "session-e", "session-f", "session-g", "session-h"};
  const bool scenes_in[] = {true, true, true, false, true, true, false, false};
  const bool buttons_in[] = {true, true, false, true, false, false, true, false};
  AutocaptureLimiter limiter(c);
  for (int i = 0; i < 8; ++i) {
    CHECK_EQ(limiter.TryAdmit(AutocaptureGroup::kScenes, ConsentLevel::kAnonymous, ids[i]).allowed, scenes_in[i]);
    CHECK_EQ(limiter.TryAdmit(AutocaptureGroup::kButtonClicks, ConsentLevel::kAnonymous, ids[i]).allowed, buttons_in[i]);
  }
}

TEST(an_achievement_type_is_sent_as_an_extra_property_and_the_id_and_name_always_are) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  AchievementUnlockedEvent plain;
  plain.achievement_id = "first_win";
  plain.achievement_name = "First win";
  Event e;
  CHECK_TRUE(plain.Build(&e).ok);
  CHECK_TRUE(r.client.Track(e).ok);
  AchievementUnlockedEvent typed = plain;
  typed.achievement_id = "all_maps";
  typed.achievement_type = AchievementType::kCollection;
  CHECK_TRUE(typed.Build(&e).ok);
  CHECK_TRUE(r.client.Track(e).ok);
  CHECK_EQ(r.Props("achievement_unlocked", 0), std::string(R"({"achievement_id":"first_win","achievement_name":"First win"})"));
  CHECK_EQ(r.Props("achievement_unlocked", 1),
           std::string(R"({"achievement_id":"all_maps","achievement_name":"First win","achievement_type":"collection"})"));
  AchievementUnlockedEvent missing;
  CHECK_TRUE(!missing.Build(&e).ok);
}

TEST(limiter_ignores_config_edits_after_construction) {
  AutocaptureConfig c;
  AutocaptureLimiter limiter(c);
  c.scenes.enabled = false;
  CHECK_TRUE(limiter.IsEnabled(AutocaptureGroup::kScenes));
}

TEST(limiter_name_clash_names_the_group_and_warns_once_per_name) {
  AutocaptureLimiter limiter{AutocaptureConfig()};
  AutocaptureGroup group = AutocaptureGroup::kButtonClicks;
  CHECK_TRUE(limiter.NoteNameClash("scene_loaded", ConsentLevel::kAnonymous, &group));
  CHECK_TRUE(group == AutocaptureGroup::kScenes);
  CHECK_TRUE(!limiter.NoteNameClash("scene_loaded", ConsentLevel::kAnonymous, &group));
  CHECK_TRUE(limiter.NoteNameClash("scene_unloaded", ConsentLevel::kAnonymous, &group));  // each name on its own
  CHECK_TRUE(limiter.NoteNameClash("first_launch", ConsentLevel::kFull, &group));
  CHECK_TRUE(limiter.NoteNameClash("app_updated", ConsentLevel::kFull, &group));
  CHECK_TRUE(!limiter.NoteNameClash("button_clicked", ConsentLevel::kAnonymous, &group));  // group is off by default
  CHECK_TRUE(!limiter.NoteNameClash("my_event", ConsentLevel::kAnonymous, &group));
  CHECK_TRUE(!limiter.NoteNameClash("purchase", ConsentLevel::kAnonymous, &group));
}

TEST(limiter_name_clash_does_not_warn_below_the_minimum_consent_or_use_up_the_warning) {
  AutocaptureLimiter limiter{AutocaptureConfig()};
  AutocaptureGroup group = AutocaptureGroup::kScenes;
  CHECK_TRUE(!limiter.NoteNameClash("scene_loaded", ConsentLevel::kNone, &group));
  CHECK_TRUE(limiter.NoteNameClash("scene_loaded", ConsentLevel::kAnonymous, &group));
}

TEST(limiter_built_in_clash_covers_the_names_the_sdk_always_sends) {
  AutocaptureConfig off;
  off.scenes.enabled = off.first_launch.enabled = off.app_updated.enabled = false;
  AutocaptureLimiter limiter(off);  // groups off does not matter: built-in events have no switch
  for (const char* name : {"game_launch", "session_start", "session_end", "session_heartbeat",
                           "tracking_authorization_changed", "install_referrer_received"}) {
    CHECK_TRUE(limiter.NoteBuiltInClash(name, ConsentLevel::kAnonymous));
    CHECK_TRUE(!limiter.NoteBuiltInClash(name, ConsentLevel::kAnonymous));
  }
  CHECK_TRUE(!limiter.NoteBuiltInClash("my_event", ConsentLevel::kAnonymous));
  CHECK_TRUE(!AutocaptureLimiter(off).NoteBuiltInClash("game_launch", ConsentLevel::kNone));
}

TEST(scene_tracker_remembers_the_screen_and_each_additive_level_once) {
  SceneTracker t;
  CHECK_TRUE(t.RecordLoad("Menu", false).empty());
  CHECK_EQ(t.RecordLoad("Level", false), std::string("Menu"));
  CHECK_EQ(t.RecordLoad("Overlay", true), std::string("Level"));  // an additive load is not the new screen
  CHECK_EQ(t.screen(), std::string("Level"));
  t.TrackAdditive(1, "Overlay");
  t.TrackAdditive(2, "Overlay");  // two levels with one name stay apart
  std::string name;
  CHECK_TRUE(t.TryRecordUnload(1, &name) && name == "Overlay");
  CHECK_TRUE(!t.TryRecordUnload(1, &name));
  CHECK_TRUE(t.TryRecordUnload(2, &name));
  t.TrackAdditive(3, "A");
  t.ForgetAdditive();
  CHECK_TRUE(!t.TryRecordUnload(3, &name));
  t.Reset();
  CHECK_TRUE(t.screen().empty());
}

// Level events

TEST(a_map_load_sends_scene_loaded_with_the_previous_map) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("MainMenu", false);
  r.client.OnSceneLoaded("Level1", false);
  CHECK_EQ(r.Props("scene_loaded", 0), std::string(R"({"scene_name":"MainMenu","load_mode":"single"})"));
  CHECK_EQ(r.Props("scene_loaded", 1),
           std::string(R"({"scene_name":"Level1","load_mode":"single","previous_scene_name":"MainMenu"})"));
  const Value msg = r.Of("scene_loaded")[0];
  CHECK_EQ(Str(msg, "surface"), std::string("unreal"));
  CHECK_EQ(Str(msg, "consentLevel"), std::string("anonymous"));
}

TEST(an_additive_level_unload_is_reported_only_when_its_load_was) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("Main", false, 1);
  r.client.OnSceneLoaded("Overlay", true, 7);
  r.client.OnSceneUnloaded(1);  // a replaced map has no unload event: the next load says where the player went
  r.client.OnSceneUnloaded(7);
  r.client.OnSceneUnloaded(7);  // once
  r.client.OnSceneUnloaded(99);  // never reported as loaded
  CHECK_EQ(r.Count("scene_unloaded"), std::size_t(1));
  CHECK_EQ(r.Props("scene_unloaded"), std::string(R"({"scene_name":"Overlay","load_mode":"additive"})"));
  CHECK_EQ(r.Props("scene_loaded", 1),
           std::string(R"({"scene_name":"Overlay","load_mode":"additive","previous_scene_name":"Main"})"));
}

TEST(an_unload_needs_a_reported_load_even_when_the_cap_dropped_it) {
  Rig r;
  r.tweak = [](Config& c) { c.autocapture = WithCap(1); };
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("Main", false);
  r.client.OnSceneLoaded("Overlay", true, 5);  // over the cap, so it is not reported ...
  r.client.OnSceneUnloaded(5);                 // ... and neither is its close
  CHECK_EQ(r.Count("scene_loaded"), std::size_t(1));
  CHECK_EQ(r.Count("scene_unloaded"), std::size_t(0));
}

TEST(level_events_stop_at_fifty_per_session_and_a_new_session_starts_fresh) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  for (int i = 0; i < 60; ++i) r.client.OnSceneLoaded("Level" + std::to_string(i), false);
  CHECK_EQ(r.Count("scene_loaded"), std::size_t(50));
  r.client.Reset();  // logout starts a new session with its own cap
  r.client.OnSceneLoaded("After", false);
  CHECK_EQ(r.Count("scene_loaded"), std::size_t(51));
}

TEST(the_cap_counts_loads_and_unloads_together) {
  Rig r;
  r.tweak = [](Config& c) { c.autocapture = WithCap(3); };
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("A", true, 1);
  r.client.OnSceneUnloaded(1);
  r.client.OnSceneLoaded("B", true, 2);
  r.client.OnSceneUnloaded(2);  // fourth: dropped
  CHECK_EQ(r.Count("scene_loaded") + r.Count("scene_unloaded"), std::size_t(3));
}

TEST(a_session_sampled_out_sends_no_level_events) {
  Rig r;
  r.tweak = [](Config& c) { c.autocapture.scenes.session_sample_rate = 0; };
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("A", false);
  CHECK_EQ(r.Count("scene_loaded"), std::size_t(0));
}

TEST(level_events_can_be_switched_off) {
  Rig r;
  r.tweak = [](Config& c) { c.autocapture.scenes.enabled = false; };
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("A", true, 1);
  r.client.OnSceneUnloaded(1);
  CHECK_EQ(r.Count("scene_loaded") + r.Count("scene_unloaded"), std::size_t(0));
  CHECK_TRUE(!r.client.IsAutocaptureEnabled(AutocaptureGroup::kScenes));
}

TEST(a_level_loaded_before_init_is_not_sent_but_is_the_previous_level) {
  Rig r;
  r.client.OnSceneLoaded("Boot", false);  // before Init
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("Menu", false);
  CHECK_EQ(r.Count("scene_loaded"), std::size_t(1));
  CHECK_EQ(r.Props("scene_loaded"), std::string(R"({"scene_name":"Menu","load_mode":"single","previous_scene_name":"Boot"})"));
}

TEST(level_events_need_consent_and_a_level_seen_without_it_is_forgotten) {
  Rig r;
  r.client.OnSceneLoaded("Boot", false);  // before Init, consent unknown
  r.Init(ConsentLevel::kNone);            // Init finds consent too low and forgets it
  r.client.OnSceneLoaded("Menu", false);  // dropped, and not remembered
  CHECK_EQ(r.Count("scene_loaded"), std::size_t(0));
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("Level", false);
  CHECK_EQ(r.Props("scene_loaded"), std::string(R"({"scene_name":"Level","load_mode":"single"})"));
}

TEST(dropping_to_none_forgets_the_screen_and_the_open_additive_levels) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("Menu", false, 1);
  r.client.OnSceneLoaded("Overlay", true, 2);
  r.client.SetConsent(ConsentLevel::kNone);
  r.client.OnSceneUnloaded(2);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(r.Count("scene_unloaded"), std::size_t(0));  // its load belongs to a session that ended
  r.client.OnSceneLoaded("Level", false, 3);
  CHECK_EQ(r.Props("scene_loaded", 2), std::string(R"({"scene_name":"Level","load_mode":"single"})"));
}

TEST(level_events_after_shutdown_do_nothing_and_open_levels_are_forgotten) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("Overlay", true, 4);
  r.client.Shutdown();
  r.client.OnSceneLoaded("Ignored", false);
  r.client.OnSceneUnloaded(4);
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneUnloaded(4);  // the earlier run's level
  CHECK_EQ(r.Count("scene_unloaded"), std::size_t(0));
  r.client.OnSceneLoaded("Next", false);
  // "Ignored" was seen while the SDK was off, so it is the previous level, as in Unity.
  CHECK_TRUE(Contains(r.Props("scene_loaded", 1), R"("previous_scene_name":"Ignored")"));
}

TEST(level_events_below_anonymous_are_dropped_not_held_as_in_unity) {
  Rig r;
  r.Init(ConsentLevel::kNone);
  r.client.OnSceneLoaded("Menu", false);
  r.client.SetConsent(ConsentLevel::kFull);
  r.client.OnSceneLoaded("Level", false);
  CHECK_EQ(Str(r.Of("scene_loaded")[0], "consentLevel"), std::string("full"));
  CHECK_EQ(r.Count("scene_loaded"), std::size_t(1));
}

// first_launch and app_updated go through the same limits

TEST(first_launch_can_be_switched_off_and_the_version_is_still_recorded) {
  Rig r;
  r.tweak = [](Config& c) { c.autocapture.first_launch.enabled = false; };
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(r.Count("first_launch"), std::size_t(0));
  r.client.Shutdown();
  r.tweak = nullptr;
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(r.Count("first_launch"), std::size_t(0));  // switching it on later does not replay a stale event
}

TEST(a_held_first_launch_respects_the_switch_and_sampling_when_consent_arrives) {
  Rig r;
  r.tweak = [](Config& c) { c.autocapture.first_launch.enabled = false; };
  r.Init(ConsentLevel::kNone);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(r.Count("first_launch"), std::size_t(0));

  Rig sampled;
  sampled.tweak = [](Config& c) { c.autocapture.first_launch.session_sample_rate = 0; };
  sampled.Init(ConsentLevel::kNone);
  sampled.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(sampled.Count("first_launch"), std::size_t(0));
}

TEST(a_held_app_updated_keeps_both_versions_until_consent_arrives) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.Shutdown();
  r.tweak = [](Config& c) { c.launch_properties.Set("version", "2.0"); };
  r.Init(ConsentLevel::kNone);
  CHECK_EQ(r.Count("app_updated"), std::size_t(0));
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(r.Props("app_updated"), std::string(R"({"previous_version":"1.0","version":"2.0"})"));
}

TEST(app_updated_can_be_switched_off) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.Shutdown();
  r.tweak = [](Config& c) {
    c.launch_properties.Set("version", "2.0");
    c.autocapture.app_updated.enabled = false;
  };
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(r.Count("app_updated"), std::size_t(0));
}

// Button clicks

TEST(button_clicks_are_off_by_default) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(!r.client.IsAutocaptureEnabled(AutocaptureGroup::kButtonClicks));
  r.client.OnButtonClicked("PlayButton");
  CHECK_EQ(r.Count("button_clicked"), std::size_t(0));
}

TEST(a_button_click_sends_the_name_the_type_and_the_current_map) {
  Rig r;
  r.tweak = [](Config& c) { c.autocapture.button_clicks.enabled = true; };
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.client.IsAutocaptureEnabled(AutocaptureGroup::kButtonClicks));
  r.client.OnButtonClicked("Back");  // no map yet: the scene is left out
  r.client.OnSceneLoaded("Settings", false);
  r.client.OnButtonClicked("Back");
  r.client.OnButtonClicked("Back", "button", "Other");  // an explicit scene wins
  CHECK_EQ(r.Props("button_clicked", 0), std::string(R"({"element_id":"Back","element_type":"button"})"));
  CHECK_EQ(r.Props("button_clicked", 1), std::string(R"({"element_id":"Back","element_type":"button","scene_name":"Settings"})"));
  CHECK_EQ(r.Props("button_clicked", 2), std::string(R"({"element_id":"Back","element_type":"button","scene_name":"Other"})"));
  CHECK_EQ(Str(r.Of("button_clicked")[0], "surface"), std::string("unreal"));
}

TEST(a_click_with_no_name_is_skipped_and_does_not_spend_the_cap) {
  Rig r;
  r.tweak = [](Config& c) { c.autocapture = WithCap(1); };
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnButtonClicked("");
  r.client.OnButtonClicked("Play");
  CHECK_EQ(r.Count("button_clicked"), std::size_t(1));
}

TEST(button_clicks_stop_at_the_cap_and_a_new_session_starts_fresh) {
  Rig r;
  r.tweak = [](Config& c) { c.autocapture.button_clicks.enabled = true; };
  r.Init(ConsentLevel::kAnonymous);
  for (int i = 0; i < 80; ++i) r.client.OnButtonClicked("B" + std::to_string(i));
  CHECK_EQ(r.Count("button_clicked"), std::size_t(50));
  r.client.Reset();  // logout starts a new session with its own cap
  r.client.OnButtonClicked("After");
  CHECK_EQ(r.Count("button_clicked"), std::size_t(51));
}

TEST(button_clicks_in_a_sampled_out_session_send_nothing) {
  Rig r;
  r.tweak = [](Config& c) {
    c.autocapture.button_clicks.enabled = true;
    c.autocapture.button_clicks.session_sample_rate = 0;
  };
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnButtonClicked("Play");
  CHECK_EQ(r.Count("button_clicked"), std::size_t(0));
}

TEST(button_clicks_need_consent_and_a_long_name_is_cut_to_256_characters) {
  Rig r;
  r.tweak = [](Config& c) { c.autocapture.button_clicks.enabled = true; };
  r.Init(ConsentLevel::kNone);
  r.client.OnButtonClicked("Play");
  CHECK_EQ(r.Count("button_clicked"), std::size_t(0));
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.client.OnButtonClicked(std::string(400, 'x'));
  const auto clicks = r.Of("button_clicked");
  CHECK_EQ(clicks.size(), std::size_t(1));
  CHECK_EQ(clicks[0].Find("properties")->Find("element_id")->AsString()->size(), std::size_t(256));
}

TEST(button_clicks_before_init_and_after_shutdown_do_nothing) {
  Rig r;
  r.tweak = [](Config& c) { c.autocapture.button_clicks.enabled = true; };
  r.client.OnButtonClicked("Early");
  CHECK_TRUE(!r.client.IsAutocaptureEnabled(AutocaptureGroup::kButtonClicks));
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.client.IsAutocaptureEnabled(AutocaptureGroup::kButtonClicks));
  r.client.Shutdown();
  r.client.OnButtonClicked("Late");
  CHECK_TRUE(!r.client.IsAutocaptureEnabled(AutocaptureGroup::kButtonClicks));
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(r.Count("button_clicked"), std::size_t(0));
}

TEST(event_names_do_not_start_with_an_underscore_and_stay_small) {
  for (const char* name : {kSceneLoaded, kSceneUnloaded, kButtonClicked}) {
    CHECK_TRUE(name[0] != '_');
    CHECK_TRUE(std::string(name).size() <= kMaxFieldLength);
  }
}

// The duplicate warning

TEST(track_with_a_group_event_name_warns_once_names_the_group_and_still_sends) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.client.Track("scene_loaded").ok);
  CHECK_TRUE(r.client.Track("scene_loaded").ok);
  CHECK_EQ(r.warnings.size(), std::size_t(1));
  CHECK_TRUE(Contains(r.warnings[0], "scene_loaded"));
  CHECK_TRUE(Contains(r.warnings[0], "arrive twice"));
  CHECK_TRUE(Contains(r.warnings[0], "level events"));
  CHECK_EQ(r.Count("scene_loaded"), std::size_t(2));  // the game's own event is still sent
  r.client.Track("scene_unloaded");  // a separate name warns separately
  r.client.Track("first_launch");
  r.client.Track("app_updated");
  CHECK_EQ(r.warnings.size(), std::size_t(4));
}

TEST(a_typed_event_path_warns_too) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  Event e;
  e.name = "first_launch";
  CHECK_TRUE(r.client.Track(e).ok);
  CHECK_EQ(r.warnings.size(), std::size_t(1));
}

TEST(a_group_that_is_off_does_not_warn) {
  Rig r;
  r.tweak = [](Config& c) {
    c.autocapture.scenes.enabled = false;
    c.autocapture.first_launch.enabled = false;
  };
  r.Init(ConsentLevel::kAnonymous);
  r.client.Track("scene_loaded");
  r.client.Track("first_launch");
  r.client.Track("button_clicked");  // off by default
  CHECK_TRUE(r.warnings.empty());
  CHECK_EQ(r.Count("button_clicked"), std::size_t(1));
}

TEST(button_clicked_warns_only_once_the_group_is_switched_on) {
  Rig r;
  r.tweak = [](Config& c) { c.autocapture.button_clicks.enabled = true; };
  r.Init(ConsentLevel::kAnonymous);
  r.client.Track("button_clicked");
  CHECK_EQ(r.warnings.size(), std::size_t(1));
  CHECK_TRUE(Contains(r.warnings[0], "button clicks"));
}

TEST(names_the_sdk_always_sends_warn_even_with_every_group_off) {
  Rig r;
  r.tweak = [](Config& c) {
    c.autocapture.scenes.enabled = false;
    c.autocapture.first_launch.enabled = false;
    c.autocapture.app_updated.enabled = false;
  };
  r.Init(ConsentLevel::kAnonymous);
  r.client.Track("game_launch");
  r.client.Track("game_launch");
  r.client.Track("session_start");
  CHECK_EQ(r.warnings.size(), std::size_t(2));
  CHECK_TRUE(Contains(r.warnings[0], "cannot be switched off"));
  CHECK_EQ(r.Count("game_launch"), std::size_t(3));  // the SDK's own plus the game's two
}

TEST(no_warning_at_consent_none_and_none_for_the_sdks_own_events) {
  Rig r;
  r.Init(ConsentLevel::kNone);
  r.client.Track("scene_loaded");
  r.client.Track("game_launch");
  CHECK_TRUE(r.warnings.empty());
  r.client.SetConsent(ConsentLevel::kAnonymous);  // the SDK sends session_start, first_launch and so on itself
  r.client.OnSceneLoaded("Menu", false);
  r.client.Flush();
  CHECK_TRUE(r.warnings.empty());
}

TEST(a_name_that_is_not_automatic_never_warns) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.Track("level_complete");
  r.client.Track("purchase", [] {
    Value v = Value::MakeObject();
    v.Set("currency", "USD").Set("value", "1.00");
    return v;
  }());
  CHECK_TRUE(r.warnings.empty());
}

TEST(the_warning_comes_again_after_shutdown_and_init) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.Track("scene_loaded");
  r.client.Shutdown();
  r.Init(ConsentLevel::kAnonymous);
  r.client.Track("scene_loaded");
  CHECK_EQ(r.warnings.size(), std::size_t(2));
}

TEST(without_a_warning_callback_the_warning_goes_to_the_log) {
  Rig r;
  std::vector<std::string> log;
  r.tweak = [&](Config& c) {
    c.on_warning = nullptr;
    c.on_log = [&](const std::string& line) { log.push_back(line); };
  };
  r.Init(ConsentLevel::kAnonymous);
  r.client.Track("scene_loaded");
  bool found = false;
  for (const std::string& line : log) found = found || Contains(line, "arrive twice");
  CHECK_TRUE(found);
}

// Review follow-ups: the held events, callbacks that call Shutdown, the flush lifecycle and the scene tracker

namespace {
// A rig whose second run (version 2.0) holds first_launch is not possible, so app_updated is held through an upgrade.
void HoldAppUpdated(Rig& r, const std::function<void(Config&)>& extra = nullptr) {
  r.Init(ConsentLevel::kAnonymous);
  r.client.Shutdown();
  r.tweak = [extra](Config& c) {
    c.launch_properties.Set("version", "2.0");
    if (extra) extra(c);
  };
  r.Init(ConsentLevel::kNone);
}
}  // namespace

TEST(erase_and_stop_drops_held_first_launch_and_app_updated) {
  Rig first;
  first.Init(ConsentLevel::kNone);
  first.client.EraseAndStop();
  first.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(first.Count("first_launch"), std::size_t(0));

  Rig updated;
  HoldAppUpdated(updated);
  updated.client.EraseAndStop();
  updated.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(updated.Count("app_updated"), std::size_t(0));
}

TEST(shutdown_clears_held_first_launch_and_app_updated) {
  Rig first;
  first.Init(ConsentLevel::kNone);
  first.client.Shutdown();
  first.Init(ConsentLevel::kNone);
  first.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(first.Count("first_launch"), std::size_t(0));

  Rig updated;
  HoldAppUpdated(updated);
  updated.client.Shutdown();
  updated.Init(ConsentLevel::kNone);  // the version was recorded on the first run, so nothing is held again
  updated.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(updated.Count("app_updated"), std::size_t(0));
}

TEST(held_events_are_dropped_when_their_group_is_off_sampled_out_or_capped) {
  Rig cap_first;
  cap_first.tweak = [](Config& c) { c.autocapture.first_launch.max_events_per_session = 0; };
  cap_first.Init(ConsentLevel::kNone);
  cap_first.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(cap_first.Count("first_launch"), std::size_t(0));

  Rig off;
  HoldAppUpdated(off, [](Config& c) { c.autocapture.app_updated.enabled = false; });
  off.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(off.Count("app_updated"), std::size_t(0));

  Rig sampled;
  HoldAppUpdated(sampled, [](Config& c) { c.autocapture.app_updated.session_sample_rate = 0; });
  sampled.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(sampled.Count("app_updated"), std::size_t(0));

  Rig capped;
  HoldAppUpdated(capped, [](Config& c) { c.autocapture.app_updated.max_events_per_session = 0; });
  capped.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(capped.Count("app_updated"), std::size_t(0));
}

TEST(every_group_has_its_own_cap_sampling_and_fresh_start_in_a_new_session) {
  for (const AutocaptureGroup group : {AutocaptureGroup::kFirstLaunch, AutocaptureGroup::kAppUpdated}) {
    AutocaptureLimiter limiter{AutocaptureConfig()};
    CHECK_TRUE(limiter.TryAdmit(group, ConsentLevel::kAnonymous, "s1").allowed);
    const auto first = limiter.TryAdmit(group, ConsentLevel::kAnonymous, "s1");
    CHECK_TRUE(!first.allowed && first.first_time_limited);
    const auto second = limiter.TryAdmit(group, ConsentLevel::kAnonymous, "s1");
    CHECK_TRUE(!second.allowed && !second.first_time_limited);
    CHECK_TRUE(limiter.TryAdmit(group, ConsentLevel::kAnonymous, "s2").allowed);
  }
  AutocaptureConfig none;
  none.app_updated.session_sample_rate = 0;
  AutocaptureLimiter sampled(none);
  CHECK_TRUE(!sampled.TryAdmit(AutocaptureGroup::kAppUpdated, ConsentLevel::kAnonymous, "s1").allowed);
  CHECK_TRUE(sampled.TryAdmit(AutocaptureGroup::kFirstLaunch, ConsentLevel::kAnonymous, "s1").allowed);
}

TEST(a_map_dropped_by_its_group_is_still_the_current_map_and_survives_shutdown) {
  Rig r;
  r.tweak = [](Config& c) {
    c.autocapture.scenes.enabled = false;
    c.autocapture.button_clicks.enabled = true;
  };
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("Settings", false);
  r.client.OnButtonClicked("Back");
  CHECK_EQ(r.Props("button_clicked"), std::string(R"({"element_id":"Back","element_type":"button","scene_name":"Settings"})"));
  r.client.Shutdown();
  r.tweak = nullptr;
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("Level", false);
  CHECK_TRUE(Contains(r.Props("scene_loaded"), R"("previous_scene_name":"Settings")"));
}

TEST(a_new_map_forgets_the_old_maps_sublevels_and_a_reused_handle_is_not_mislabelled) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.OnSceneLoaded("Menu", false);
  r.client.OnSceneLoaded("Shop", true, 7);
  r.client.OnSceneLoaded("Arena", false);  // Menu and Shop are gone without an unload call
  r.client.OnSceneUnloaded(7);
  CHECK_EQ(r.Count("scene_unloaded"), std::size_t(0));

  r.client.OnSceneLoaded("Lobby", true, 9);
  r.client.OnSceneUnloaded(9);
  CHECK_EQ(r.Count("scene_unloaded"), std::size_t(1));
  // The address 9 is reused by a level whose load was dropped: its close must not carry the old name.
  const AutocaptureConfig capped = WithCap(1);
  Rig tight;
  tight.tweak = [capped](Config& c) { c.autocapture = capped; };
  tight.Init(ConsentLevel::kAnonymous);
  tight.client.OnSceneLoaded("First", true, 9);   // sent, tracked
  tight.client.OnSceneLoaded("Second", true, 9);  // dropped by the cap, so the stale entry must go
  tight.client.Reset();                           // a new session has a fresh cap, so only the handle can stop the unload
  tight.client.OnSceneUnloaded(9);
  CHECK_EQ(tight.Count("scene_unloaded"), std::size_t(0));
}

// Callbacks that call Shutdown

TEST(shutdown_from_the_error_callback_of_a_failed_send_is_safe) {
  Rig r;
  r.tweak = [&r](Config& c) {
    c.on_error = [&r](const AudienceError&) { r.client.Shutdown(); };
  };
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(500); };
  int calls = 0;
  r.client.Flush([&](const FlushResult& result) {
    ++calls;
    CHECK_TRUE(!result.ok);
  });
  CHECK_EQ(calls, 1);
  CHECK_TRUE(!r.client.initialized());
  r.tweak = nullptr;
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200); };
  r.Init(ConsentLevel::kAnonymous);  // starts cleanly and the events saved before go out
  CHECK_TRUE(r.client.initialized());
  FlushResult again{false, "unset"};
  r.client.Flush([&](const FlushResult& result) { again = result; });
  CHECK_TRUE(again.ok);
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));
}

TEST(shutdown_from_the_error_callback_of_a_timer_send_is_safe) {
  Rig r;
  r.tweak = [&r](Config& c) {
    c.on_error = [&r](const AudienceError&) { r.client.Shutdown(); };
  };
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(400, "no"); };
  r.clock.AdvanceSeconds(10);
  r.client.Tick();
  CHECK_TRUE(!r.client.initialized());
}

TEST(shutdown_from_the_error_callback_of_a_failed_consent_sync_is_safe) {
  Rig r;
  r.tweak = [&r](Config& c) {
    c.on_error = [&r](const AudienceError&) { r.client.Shutdown(); };
  };
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest& req) { return req.method == "PUT" ? FakeHttp::Status(400, "no") : FakeHttp::Status(200); };
  r.client.SetConsent(ConsentLevel::kFull);
  CHECK_TRUE(!r.client.initialized());
}

TEST(shutdown_from_the_consent_persist_error_callback_is_safe) {
  Rig r;
  r.tweak = [&r](Config& c) {
    c.on_error = [&r](const AudienceError&) { r.client.Shutdown(); };
  };
  r.Init(ConsentLevel::kAnonymous);
  r.files.fail_writes = true;
  r.client.SetConsent(ConsentLevel::kFull);
  CHECK_TRUE(!r.client.initialized());
}

TEST(shutdown_from_the_warning_callback_drops_the_event_that_caused_it) {
  Rig r;
  r.tweak = [&r](Config& c) {
    c.on_warning = [&r](const std::string&) { r.client.Shutdown(); };
  };
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.client.Track("scene_loaded").ok);
  CHECK_TRUE(!r.client.initialized());
  r.tweak = nullptr;
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(r.Count("scene_loaded"), std::size_t(0));
}

TEST(erase_and_stop_leaves_nothing_on_disk_when_the_error_callback_shuts_down) {
  Rig r;
  r.tweak = [&r](Config& c) { c.on_error = [&r](const AudienceError&) { r.client.Shutdown(); }; };
  r.Init(ConsentLevel::kAnonymous);
  r.client.Track("x");
  r.http.handler = [](const HttpRequest& q) { return q.method == "PUT" ? FakeHttp::Status(400, "no") : FakeHttp::Status(200); };
  r.client.EraseAndStop();
  CHECK_TRUE(!r.client.initialized());
  CHECK_TRUE(r.files.List(kQueueDir).empty());
}

TEST(erase_and_stop_warns_when_the_identity_cannot_be_deleted) {
  const auto identity_warnings = [](const Rig& r) {
    return std::count_if(r.warnings.begin(), r.warnings.end(),
                         [](const std::string& w) { return w.find("anonymous and device IDs") != std::string::npos; });
  };
  for (const ConsentLevel start : {ConsentLevel::kAnonymous, ConsentLevel::kNone}) {
    Rig r;
    r.Init(ConsentLevel::kAnonymous);
    r.client.AnonymousId();
    if (start == ConsentLevel::kNone) {
      r.client.Shutdown();
      r.Init(ConsentLevel::kNone);
    }
    r.files.fail_removes = true;
    r.client.EraseAndStop();
    CHECK_EQ(identity_warnings(r), 1);
    CHECK_TRUE(r.files.Exists(kIdentityFile));
    CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kNone);
    r.files.fail_removes = false;
    r.warnings.clear();
    r.client.EraseAndStop();
    CHECK_EQ(identity_warnings(r), 0);
    CHECK_TRUE(!r.files.Exists(kIdentityFile));
  }
}

TEST(set_consent_none_warns_once_when_the_identity_cannot_be_deleted) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.AnonymousId();
  r.files.fail_removes = true;
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(std::count_if(r.warnings.begin(), r.warnings.end(),
                         [](const std::string& w) { return w.find("anonymous and device IDs") != std::string::npos; }),
           1);
}

TEST(erase_and_stop_is_safe_when_the_warning_about_an_undeletable_identity_shuts_the_client_down) {
  for (const ConsentLevel start : {ConsentLevel::kAnonymous, ConsentLevel::kNone}) {
    Rig r;
    r.tweak = [&r](Config& c) {
      c.on_warning = [&r](const std::string& w) {
        if (w.find("anonymous and device IDs") != std::string::npos) r.client.Shutdown();
      };
    };
    r.Init(ConsentLevel::kAnonymous);
    r.client.AnonymousId();
    if (start == ConsentLevel::kNone) {
      r.client.Shutdown();
      r.Init(ConsentLevel::kNone);
    }
    r.files.fail_removes = true;
    r.client.EraseAndStop();
    CHECK_TRUE(!r.client.initialized());
    CHECK_TRUE(ConsentStore(r.files).Load() == ConsentLevel::kNone);
  }
}

TEST(shutdown_from_the_error_callback_of_a_consent_sync_started_by_tick_is_safe) {
  Rig r;
  bool armed = false;
  r.tweak = [&](Config& c) {
    c.on_error = [&](const AudienceError&) {
      if (armed) r.client.Shutdown();
    };
  };
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest& q) { return q.method == "PUT" ? FakeHttp::Status(503) : FakeHttp::Status(200); };
  r.client.SetConsent(ConsentLevel::kFull);  // the sync is kept for a retry
  r.http.handler = [](const HttpRequest& q) { return q.method == "PUT" ? FakeHttp::Status(400, "no") : FakeHttp::Status(200); };
  armed = true;
  r.clock.AdvanceSeconds(10);
  r.client.Tick();
  CHECK_TRUE(!r.client.initialized());
}

TEST(shutdown_from_the_setup_warning_callback_during_init_is_safe) {
  Rig r;
  r.tweak = [&r](Config& c) { c.on_warning = [&r](const std::string&) { r.client.Shutdown(); }; };
  CHECK_TRUE(r.client.Init(r.Make(ConsentLevel::kFull)).ok);  // Full as the default consent logs a setup warning
  CHECK_TRUE(!r.client.initialized());
}

TEST(shutdown_from_the_cap_log_callback_while_held_events_are_released_is_safe) {
  Rig r;
  r.tweak = [&r](Config& c) {
    c.autocapture.first_launch.max_events_per_session = 0;
    c.on_log = [&r](const std::string& line) {
      if (Contains(line, "Autocapture cap")) r.client.Shutdown();
    };
  };
  r.Init(ConsentLevel::kNone);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(!r.client.initialized());
}

TEST(init_again_from_the_error_callback_does_not_free_the_running_callback) {
  Rig r;
  const std::string padding(200, 'x');  // keeps the closure on the heap, where a use after free shows
  r.tweak = [&r, padding](Config& c) {
    c.on_error = [&r, padding](const AudienceError&) {
      r.client.Shutdown();
      r.tweak = nullptr;
      CHECK_TRUE(r.client.Init(r.Make(ConsentLevel::kAnonymous)).ok);
      CHECK_EQ(padding.size(), std::size_t(200));
    };
  };
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(500); };
  r.client.Flush([](const FlushResult&) {});
  CHECK_TRUE(r.client.initialized());
}

// The flush lifecycle

TEST(shutdown_fails_every_joined_flush_waiter_once) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.defer = true;
  int calls = 0;
  int failed = 0;
  auto count = [&](const FlushResult& result) {
    ++calls;
    failed += result.ok ? 0 : 1;
  };
  r.client.Flush(count);
  r.client.Flush(count);
  r.client.Shutdown();
  CHECK_EQ(calls, 2);
  CHECK_EQ(failed, 2);
  r.http.CompleteAll();  // the late response must not call anyone again
  CHECK_EQ(calls, 2);
}

TEST(a_flush_started_while_a_timer_send_is_in_flight_waits_for_it) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.defer = true;
  r.clock.AdvanceSeconds(10);
  r.client.Tick();
  CHECK_EQ(r.http.requests.size(), std::size_t(1));
  int calls = 0;
  FlushResult seen{false, "unset"};
  r.client.Flush([&](const FlushResult& result) {
    ++calls;
    seen = result;
  });
  CHECK_EQ(calls, 0);
  CHECK_EQ(r.http.requests.size(), std::size_t(1));  // it waits for the send in flight, it does not start another
  r.http.CompleteAll();
  CHECK_EQ(calls, 1);
  CHECK_TRUE(seen.ok);
  CHECK_EQ(r.http.requests.size(), std::size_t(1));
}

TEST(a_flush_started_while_a_timer_send_is_in_flight_reports_that_sends_error) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.defer = true;
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
  r.clock.AdvanceSeconds(10);
  r.client.Tick();
  int calls = 0;
  FlushResult seen;
  r.client.Flush([&](const FlushResult& result) {
    ++calls;
    seen = result;
  });
  r.http.CompleteAll();
  CHECK_EQ(calls, 1);
  CHECK_TRUE(!seen.ok);
  CHECK_EQ(seen.message, std::string("offline"));
  CHECK_TRUE(r.client.QueuedOnDisk() > std::size_t(0));
}

TEST(shutdown_while_a_flush_waits_on_a_timer_send_fails_the_flush) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.defer = true;
  r.clock.AdvanceSeconds(10);
  r.client.Tick();
  int calls = 0;
  FlushResult seen;
  r.client.Flush([&](const FlushResult& result) {
    ++calls;
    seen = result;
  });
  r.client.Shutdown();
  CHECK_EQ(calls, 1);
  CHECK_TRUE(!seen.ok);
  CHECK_TRUE(Contains(seen.message, "shut down"));
  r.http.CompleteAll();  // the late response is ignored
  CHECK_EQ(calls, 1);
}

TEST(a_flush_inside_the_backoff_window_with_nothing_queued_is_ok) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
  r.client.Flush([](const FlushResult&) {});
  r.client.EraseAndStop();  // empties the queue while the client is still inside the backoff window
  const std::size_t requests = r.http.requests.size();
  FlushResult seen{false, "unset"};
  r.client.Flush([&](const FlushResult& result) { seen = result; });
  CHECK_TRUE(seen.ok);
  CHECK_EQ(r.http.requests.size(), requests);
}

TEST(the_backoff_window_does_not_survive_shutdown_and_init) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
  r.client.Flush([](const FlushResult&) {});
  r.client.Shutdown();
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200); };
  r.Init(ConsentLevel::kAnonymous);
  FlushResult seen{false, "unset"};
  r.client.Flush([&](const FlushResult& result) { seen = result; });
  CHECK_TRUE(seen.ok);
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));
}

TEST(a_partly_rejected_batch_is_reported_as_a_failed_flush) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.http.handler = [](const HttpRequest&) {
    return FakeHttp::Status(200, R"({"rejected":1,"rejections":[{"messageId":"m1","errors":[{"field":"eventName","code":"too_long","message":"max 256"}]}]})");
  };
  FlushResult seen;
  r.client.Flush([&](const FlushResult& result) { seen = result; });
  CHECK_TRUE(!seen.ok);
  CHECK_TRUE(Contains(seen.message, "partially rejected"));
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));  // rejected events are dropped, not retried
}
