// Event blocking, SKAdNetwork rules, push events, restrictive remote config and the setup self-check.
#include "ImmutableAudienceCore/Attribution.h"
#include "check.h"
#include "fakes.h"

using namespace fakes;

namespace {

struct SkanProvider : IAttributionProvider {
  struct Update { int fine; SkanCoarse coarse; bool lock; };
  std::vector<Update> updates;
  int AttStatus() override { return 3; }
  std::optional<std::string> Idfa() override { return std::nullopt; }
  std::optional<GaidInfo> CachedGaid() override { return std::nullopt; }
  std::optional<std::string> InstallReferrer() override { return std::nullopt; }
  bool RegisterSkan() override { return true; }
  bool UpdateSkan(int fine, SkanCoarse coarse, bool lock) override { updates.push_back({fine, coarse, lock}); return true; }
  void ClearAdIds() override {}
};

struct Rig {
  FakeFiles files;
  FakeClock clock;
  SeqIds ids;
  FakeHttp http;
  SkanProvider skan;
  Client client{Client::Deps{clock, ids, files, http}};

  Config Make(ConsentLevel level, bool attribution = true) {
    Config c;
    c.publishable_key = "pk_test";
    c.consent = level;
    c.autocapture_first_launch = false;
    if (attribution) {
      c.enable_mobile_attribution = true;
      c.attribution = &skan;
    }
    return c;
  }
  std::string Labels() {
    client.Flush();
    return fakes::Labels(SentMessages(http));
  }
};

Value Props(std::initializer_list<std::pair<const char*, Value>> kv) {
  Value v = Value::MakeObject();
  for (auto& p : kv) v.Set(p.first, p.second);
  return v;
}

}  // namespace

TEST(blocked_events_are_never_sent) {
  Rig r;
  Config c = r.Make(ConsentLevel::kAnonymous, false);
  c.blocked_events = {"noisy"};
  CHECK_TRUE(r.client.Init(c).ok);
  r.client.Track("noisy");
  r.client.Track("useful");
  CHECK_EQ(r.Labels(), std::string("session_start,game_launch,useful"));
}

TEST(skan_rules_fire_from_events_and_respect_a_minimum_value) {
  Rig r;
  Config c = r.Make(ConsentLevel::kAnonymous);
  c.skan_rules = {{"tutorial_done", 5, SkanCoarse::kLow, false, 0},
                  {"big_buy", 40, SkanCoarse::kHigh, true, 5.0},
                  {"bad", 99, SkanCoarse::kNone, false, 0}};  // dropped at start
  CHECK_TRUE(r.client.Init(c).ok);
  r.client.Track("tutorial_done");
  CHECK_EQ(r.skan.updates.size(), std::size_t(1));
  CHECK_EQ(r.skan.updates[0].fine, 5);
  r.client.Track("big_buy", Props({{"value", std::string("2.50")}}));  // below the minimum
  CHECK_EQ(r.skan.updates.size(), std::size_t(1));
  r.client.Track("big_buy", Props({{"value", std::string("9.99")}}));  // numeric string
  CHECK_EQ(r.skan.updates.size(), std::size_t(2));
  CHECK_TRUE(r.skan.updates[1].fine == 40 && r.skan.updates[1].lock && r.skan.updates[1].coarse == SkanCoarse::kHigh);
  r.client.Track("bad");
  CHECK_EQ(r.skan.updates.size(), std::size_t(2));
  r.client.SetConsent(ConsentLevel::kNone);
  r.client.Track("tutorial_done");  // nothing at None
  CHECK_EQ(r.skan.updates.size(), std::size_t(2));
}

TEST(push_token_needs_full_consent_and_is_sent_once_per_token) {
  Rig r;
  CHECK_TRUE(r.client.Init(r.Make(ConsentLevel::kAnonymous, false)).ok);
  CHECK_TRUE(r.client.RegisterPushToken("tok1", PushProvider::kApns).ok);
  CHECK_EQ(r.Labels(), std::string("session_start,game_launch"));  // Anonymous: not sent
  r.client.SetConsent(ConsentLevel::kFull);
  CHECK_TRUE(r.client.RegisterPushToken("tok1", PushProvider::kApns).ok);
  CHECK_TRUE(r.client.RegisterPushToken("tok1", PushProvider::kApns).ok);  // same token: once
  CHECK_TRUE(r.client.RegisterPushToken("tok2", PushProvider::kFcm).ok);
  CHECK_TRUE(!r.client.RegisterPushToken("", PushProvider::kFcm).ok);
  const auto msgs = [&] { r.client.Flush(); return SentMessages(r.http); }();
  CHECK_EQ(Labels(msgs), std::string("session_start,game_launch,push_token_registered,push_token_registered"));
  r.client.SetConsent(ConsentLevel::kAnonymous);  // below Full the token is forgotten
  r.client.SetConsent(ConsentLevel::kFull);
  CHECK_TRUE(r.client.RegisterPushToken("tok2", PushProvider::kFcm).ok);
  const auto again = [&] { r.client.Flush(); return SentMessages(r.http); }();
  CHECK_EQ(again.size(), msgs.size() + 1);
}

TEST(push_permission_is_sent_on_first_sight_and_on_change) {
  Rig r;
  CHECK_TRUE(r.client.Init(r.Make(ConsentLevel::kAnonymous, false)).ok);
  r.client.SetPushPermission(true);
  r.client.SetPushPermission(true);
  r.client.SetPushPermission(false);
  const auto msgs = [&] { r.client.Flush(); return SentMessages(r.http); }();
  CHECK_EQ(Labels(msgs), std::string("session_start,game_launch,push_permission_changed,push_permission_changed"));
}

TEST(remote_config_can_only_restrict) {
  Rig r;
  Config c = r.Make(ConsentLevel::kAnonymous);
  c.flush_interval_seconds = 5;
  CHECK_TRUE(r.client.Init(c).ok);
  CHECK_TRUE(!r.client.ApplyRemoteConfig("not json").ok);
  CHECK_TRUE(r.client.ApplyRemoteConfig(
      "{\"flushIntervalSeconds\":1,\"blockedEvents\":[\"spam\"],"
      "\"skanRules\":[{\"event\":\"win\",\"fine\":7,\"coarse\":\"medium\"},{\"event\":\"x\",\"fine\":70}]}").ok);
  r.client.Track("spam");
  r.client.Track("win");
  CHECK_EQ(r.skan.updates.size(), std::size_t(1));  // the invalid rule was dropped, the valid one fires
  CHECK_EQ(r.skan.updates[0].fine, 7);
  CHECK_EQ(r.Labels(), std::string("session_start,game_launch,win"));
  CHECK_TRUE(r.client.ApplyRemoteConfig("{\"enabled\":false}").ok);
  r.client.Track("win2");
  CHECK_EQ(r.Labels(), std::string("session_start,game_launch,win"));  // switched off
  CHECK_TRUE(!r.client.GetStatus().enabled);
}

TEST(remote_config_is_fetched_at_start_when_asked_and_a_failure_changes_nothing) {
  Rig r;
  r.http.handler = [](const HttpRequest& req) {
    if (req.method == "GET") return FakeHttp::Status(200, "{\"blockedEvents\":[\"spam\"]}");
    return FakeHttp::Status(200, "{}");
  };
  Config c = r.Make(ConsentLevel::kAnonymous, false);
  c.fetch_remote_config = true;
  CHECK_TRUE(r.client.Init(c).ok);
  CHECK_EQ(r.http.requests[0].method, std::string("GET"));
  CHECK_TRUE(r.http.requests[0].url.find("/v1/audience/config") != std::string::npos);
  r.client.Track("spam");
  CHECK_EQ(r.Labels(), std::string("session_start,game_launch"));

  Rig none;  // nothing is fetched at consent None
  Config n = none.Make(ConsentLevel::kNone, false);
  n.fetch_remote_config = true;
  CHECK_TRUE(none.client.Init(n).ok);
  CHECK_EQ(none.http.requests.size(), std::size_t(0));

  Rig down;  // a 404 leaves the local settings alone
  down.http.handler = [](const HttpRequest& req) { return req.method == "GET" ? FakeHttp::Status(404) : FakeHttp::Status(200, "{}"); };
  Config d = down.Make(ConsentLevel::kAnonymous, false);
  d.fetch_remote_config = true;
  CHECK_TRUE(down.client.Init(d).ok);
  down.client.Track("anything");
  CHECK_EQ(down.Labels(), std::string("session_start,game_launch,anything"));
}

TEST(diagnose_flags_settings_that_look_wrong) {
  Config c;
  CHECK_TRUE(Client::Diagnose(c).size() == 1);  // no key
  c.publishable_key = "pk";
  CHECK_TRUE(Client::Diagnose(c).empty());
  c.base_url = "http://localhost";
  c.consent = ConsentLevel::kFull;
  c.skan_rules = {{"e", 99, SkanCoarse::kNone, false, 0}};
  CHECK_EQ(Client::Diagnose(c).size(), std::size_t(4));  // http, Full default, rules without attribution, invalid rule
  Rig r;
  Config bad;
  bad.publishable_key = "pk";
  bad.consent = ConsentLevel::kFull;
  CHECK_TRUE(r.client.Init(bad).ok);
  CHECK_EQ(r.client.GetStatus().warnings.size(), std::size_t(1));
}
