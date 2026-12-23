// game_launch and the advertising ID (Android): the ID is read in the launch that sends it. game_launch waits for the
// read, up to a deadline, and never carries a value from an earlier launch.
#include "ImmutableAudienceCore/Attribution.h"
#include "ImmutableAudienceCore/Constants.h"
#include "check.h"
#include "fakes.h"

using namespace fakes;

namespace {

struct ReadProvider : IAttributionProvider {
  GaidRead gaid = GaidRead::Pending();
  int att = -1;
  std::optional<std::string> idfa;
  int refreshes = 0, gaid_reads = 0;
  int AttStatus() override { return att; }
  std::optional<std::string> Idfa() override { return idfa; }
  bool RegisterSkan() override { return false; }
  std::optional<std::string> InstallReferrer() override { return std::nullopt; }
  void Refresh() override { ++refreshes; }
  GaidRead ReadGaid() override {
    ++gaid_reads;
    return gaid;
  }
};

struct Rig {
  FakeFiles files;
  FakeClock clock;
  SeqIds ids;
  FakeHttp http;
  ReadProvider provider;
  Client client{Client::Deps{clock, ids, files, http}};

  Config Make(ConsentLevel level) {
    Config c;
    c.publishable_key = "pk_test";
    c.consent = level;
    c.library_version = "0.1.0";
    c.jitter = [] { return 0.5; };
    c.enable_mobile_attribution = true;
    c.attribution = &provider;
    return c;
  }
  void Init(ConsentLevel level = ConsentLevel::kFull) { CHECK_TRUE(client.Init(Make(level)).ok); }
  // Sends everything and returns the game_launch messages.
  std::vector<Value> Launches() {
    client.Flush();
    std::vector<Value> out;
    for (const Value& m : SentMessages(http)) {
      if (Label(m) == "game_launch") out.push_back(m);
    }
    return out;
  }
  static const Value* Props(const Value& m) { return m.Find("properties"); }
  static bool Has(const Value& m, const char* key) {
    const Value* p = Props(m);
    return p && p->Find(key) != nullptr;
  }
  static std::string Text(const Value& m, const char* key) {
    const Value* p = Props(m);
    const Value* v = p ? p->Find(key) : nullptr;
    return v && v->AsString() ? *v->AsString() : "<absent>";
  }
  static bool Flag(const Value& m) {
    const Value* p = Props(m);
    const Value* v = p ? p->Find("gaid_limit_ad_tracking") : nullptr;
    return v && v->AsBool() && *v->AsBool();
  }
  // Events waiting to go out. A released game_launch adds one.
  std::size_t Queued() { return client.QueueSize(); }
};

const char* const kInitTime = "2026-01-02T03:04:05";

}  // namespace

TEST(game_launch_waits_for_the_read_then_goes_out_with_the_id) {
  Rig r;
  r.Init();
  const std::size_t held = r.Queued();
  r.clock.AdvanceSeconds(1);
  r.client.Tick();
  CHECK_EQ(r.Queued(), held);  // still waiting
  r.provider.gaid = GaidRead::Done(GaidInfo{"GAID-NOW", false});
  r.client.Tick();
  CHECK_EQ(r.Queued(), held + 1);
  const auto launches = r.Launches();
  CHECK_EQ(launches.size(), std::size_t(1));
  CHECK_EQ(Rig::Text(launches[0], "gaid"), "GAID-NOW");
  CHECK_TRUE(!Rig::Flag(launches[0]) && Rig::Has(launches[0], "gaid_limit_ad_tracking"));
  CHECK_EQ(Str(launches[0], "eventTimestamp").substr(0, 19), std::string(kInitTime));  // the Init time, not the release time
}

TEST(game_launch_sends_only_the_flag_when_the_player_limits_ad_tracking) {
  Rig r;
  r.Init();
  r.provider.gaid = GaidRead::Done(GaidInfo{"RAW-ID", true});
  r.client.Tick();
  const auto launches = r.Launches();
  CHECK_EQ(launches.size(), std::size_t(1));
  CHECK_TRUE(!Rig::Has(launches[0], "gaid") && Rig::Flag(launches[0]));
}

TEST(game_launch_treats_the_all_zeros_id_as_limit_ad_tracking) {
  Rig r;
  r.Init();
  r.provider.gaid = GaidRead::Done(GaidInfo{"00000000-0000-0000-0000-000000000000", false});
  r.client.Tick();
  const auto launches = r.Launches();
  CHECK_EQ(launches.size(), std::size_t(1));
  CHECK_TRUE(!Rig::Has(launches[0], "gaid") && Rig::Flag(launches[0]));
}

TEST(game_launch_goes_out_without_either_key_when_the_read_fails) {
  Rig r;
  r.Init();
  const std::size_t held = r.Queued();
  r.provider.gaid = GaidRead::Done();  // Google Play services answered with nothing
  r.client.Tick();
  CHECK_EQ(r.Queued(), held + 1);  // no waiting for the deadline
  const auto launches = r.Launches();
  CHECK_EQ(launches.size(), std::size_t(1));
  CHECK_TRUE(!Rig::Has(launches[0], "gaid") && !Rig::Has(launches[0], "gaid_limit_ad_tracking"));
}

TEST(game_launch_goes_out_without_either_key_when_the_read_misses_the_deadline) {
  Rig r;
  r.Init();
  const std::size_t held = r.Queued();
  r.clock.Advance(std::chrono::milliseconds(kGameLaunchHoldSeconds * 1000 - 100));
  r.client.Tick();
  CHECK_EQ(r.Queued(), held);  // just before the deadline
  r.clock.Advance(std::chrono::milliseconds(100));
  r.client.Tick();
  const auto launches = r.Launches();
  CHECK_EQ(launches.size(), std::size_t(1));
  CHECK_TRUE(!Rig::Has(launches[0], "gaid") && !Rig::Has(launches[0], "gaid_limit_ad_tracking"));
  CHECK_EQ(Str(launches[0], "eventTimestamp").substr(0, 19), std::string(kInitTime));
}

TEST(a_value_from_an_earlier_launch_is_never_used) {
  Rig r;
  r.Init();
  r.provider.gaid = GaidRead::Done(GaidInfo{"GAID-LAST-LAUNCH", false});
  r.client.Tick();
  CHECK_EQ(Rig::Text(r.Launches()[0], "gaid"), "GAID-LAST-LAUNCH");
  r.client.Shutdown();
  // The next launch's read has not finished by the deadline.
  r.provider.gaid = GaidRead::Pending();
  r.Init();
  r.clock.AdvanceSeconds(kGameLaunchHoldSeconds);
  r.client.Tick();
  const auto launches = r.Launches();
  CHECK_EQ(launches.size(), std::size_t(2));
  CHECK_TRUE(Rig::Has(launches[0], "gaid") && !Rig::Has(launches[1], "gaid") && !Rig::Has(launches[1], "gaid_limit_ad_tracking"));
  // Nothing of the ID was written to the SDK folder.
  for (const auto& f : r.files.files) CHECK_TRUE(f.second.find("GAID-LAST-LAUNCH") == std::string::npos);
}

TEST(a_platform_with_no_advertising_id_never_holds_game_launch) {
  Rig pending, none;
  pending.Init();
  none.provider.gaid = GaidRead::Done();
  none.Init();
  CHECK_EQ(none.Queued(), pending.Queued() + 1);  // game_launch is already queued
  const auto launches = none.Launches();
  CHECK_EQ(launches.size(), std::size_t(1));
  CHECK_TRUE(!Rig::Has(launches[0], "gaid") && !Rig::Has(launches[0], "gaid_limit_ad_tracking"));
}

TEST(attribution_below_full_is_never_held_and_the_provider_is_not_asked) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(r.provider.gaid_reads + r.provider.refreshes, 0);
  const auto launches = r.Launches();
  CHECK_EQ(launches.size(), std::size_t(1));
  CHECK_TRUE(!Rig::Has(launches[0], "gaid") && !Rig::Has(launches[0], "gaid_limit_ad_tracking"));
}

TEST(a_drop_to_anonymous_while_held_sends_game_launch_without_the_id_keys) {
  Rig r;
  r.provider.att = 3;
  r.provider.idfa = "IDFA-1";
  r.Init();
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.provider.gaid = GaidRead::Done(GaidInfo{"GAID-NOW", false});
  const int reads = r.provider.gaid_reads;
  r.client.Tick();
  const auto launches = r.Launches();
  CHECK_EQ(launches.size(), std::size_t(1));
  CHECK_TRUE(!Rig::Has(launches[0], "gaid") && !Rig::Has(launches[0], "gaid_limit_ad_tracking"));
  CHECK_TRUE(!Rig::Has(launches[0], "idfa"));
  CHECK_EQ(Rig::Text(launches[0], "att_status"), "authorized");  // allowed at Anonymous
  CHECK_EQ(Str(launches[0], "consentLevel"), "anonymous");
  CHECK_EQ(r.provider.gaid_reads, reads);  // not asked below Full
}

TEST(raising_consent_again_while_held_does_not_bring_the_id_back) {
  Rig r;
  r.Init();
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.client.SetConsent(ConsentLevel::kFull);
  r.provider.gaid = GaidRead::Done(GaidInfo{"GAID-NOW", false});
  r.client.Tick();
  const auto launches = r.Launches();
  CHECK_EQ(launches.size(), std::size_t(1));
  CHECK_TRUE(!Rig::Has(launches[0], "gaid") && !Rig::Has(launches[0], "gaid_limit_ad_tracking"));
}

TEST(consent_none_while_held_drops_game_launch) {
  Rig r;
  r.Init();
  r.client.SetConsent(ConsentLevel::kNone);
  r.provider.gaid = GaidRead::Done(GaidInfo{"GAID-NOW", false});
  r.client.Tick();
  CHECK_EQ(r.Launches().size(), std::size_t(0));
  r.client.SetConsent(ConsentLevel::kFull);
  r.client.Tick();
  CHECK_EQ(r.Launches().size(), std::size_t(0));  // not revived by raising consent
}

TEST(erase_and_stop_while_held_drops_game_launch) {
  Rig r;
  r.Init();
  r.client.EraseAndStop();
  r.provider.gaid = GaidRead::Done(GaidInfo{"GAID-NOW", false});
  r.client.Tick();
  CHECK_EQ(r.Launches().size(), std::size_t(0));
}

TEST(reset_while_held_drops_game_launch_like_every_unsent_event) {
  Rig r;
  r.Init();
  r.client.Reset();
  r.provider.gaid = GaidRead::Done(GaidInfo{"GAID-NOW", false});
  r.client.Tick();
  CHECK_EQ(r.Launches().size(), std::size_t(0));
}

namespace {
enum class Exit { kPause, kBackground, kFlush, kShutdown };

void ExitWhileHeld(Exit how, bool read_done) {
  Rig r;
  r.Init();
  if (read_done) r.provider.gaid = GaidRead::Done(GaidInfo{"GAID-NOW", false});
  r.clock.AdvanceSeconds(2);
  switch (how) {
    case Exit::kPause: r.client.OnPause(); break;
    case Exit::kBackground: r.client.OnBackground(); break;
    case Exit::kFlush: break;  // Launches() flushes
    case Exit::kShutdown: r.client.Shutdown(); break;
  }
  if (how == Exit::kShutdown) {
    r.provider.gaid = GaidRead::Done();
    r.Init();  // the saved events go out with the next run
  }
  const auto launches = r.Launches();
  CHECK_TRUE(!launches.empty());
  const Value& first = launches[0];
  CHECK_EQ(Str(first, "eventTimestamp").substr(0, 19), std::string(kInitTime));
  CHECK_EQ(Rig::Has(first, "gaid"), read_done);  // fresh value when done, none when still pending
  CHECK_EQ(Rig::Has(first, "gaid_limit_ad_tracking"), read_done);
}
}  // namespace

TEST(pause_releases_a_held_game_launch) {
  ExitWhileHeld(Exit::kPause, false);
  ExitWhileHeld(Exit::kPause, true);
}

TEST(background_releases_a_held_game_launch) {
  ExitWhileHeld(Exit::kBackground, false);
  ExitWhileHeld(Exit::kBackground, true);
}

TEST(flush_releases_a_held_game_launch) {
  ExitWhileHeld(Exit::kFlush, false);
  ExitWhileHeld(Exit::kFlush, true);
}

TEST(shutdown_releases_a_held_game_launch) {
  ExitWhileHeld(Exit::kShutdown, false);
  ExitWhileHeld(Exit::kShutdown, true);
}
