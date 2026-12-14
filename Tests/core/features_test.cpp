#include "ImmutableAudienceCore/Attribution.h"
#include "ImmutableAudienceCore/Distribution.h"
#include "check.h"
#include "fakes.h"

using namespace fakes;

namespace {

struct AttProvider : IAttributionProvider {
  int att = 0;
  int clears = 0;
  int AttStatus() override { return att; }
  std::optional<std::string> Idfa() override { return std::nullopt; }
  std::optional<GaidInfo> CachedGaid() override { return std::nullopt; }
  std::optional<std::string> InstallReferrer() override { return std::nullopt; }
  bool RegisterSkan() override { return true; }
  void ClearAdIds() override { ++clears; }
};

struct Rig {
  FakeFiles files;
  FakeClock clock;
  SeqIds ids;
  FakeHttp http;
  AttProvider att;
  Client client{Client::Deps{clock, ids, files, http}};

  Config Make(ConsentLevel level, double wait) {
    Config c;
    c.publishable_key = "pk_test";
    c.consent = level;
    c.enable_mobile_attribution = true;
    c.attribution = &att;
    c.att_wait_seconds = wait;
    return c;
  }
  std::string Labels() {
    client.Flush();
    return fakes::Labels(SentMessages(http));
  }
};

const Value* Prop(const std::vector<Value>& msgs, const std::string& label, const char* key) {
  for (const auto& m : msgs) {
    if (Label(m) != label) continue;
    const Value* p = m.Find("properties");
    return p ? p->Find(key) : nullptr;
  }
  return nullptr;
}

}  // namespace

TEST(att_wait_holds_game_launch_until_the_player_answers) {
  Rig r;
  CHECK_TRUE(r.client.Init(r.Make(ConsentLevel::kAnonymous, 5)).ok);
  r.client.Tick();
  CHECK_EQ(r.Labels(), std::string("session_start"));  // launch is held
  r.att.att = 3;
  r.client.Tick();
  const auto msgs = [&] { r.client.Flush(); return SentMessages(r.http); }();
  CHECK_EQ(Labels(msgs), std::string("session_start,game_launch"));
  const Value* s = Prop(msgs, "game_launch", "att_status");
  CHECK_TRUE(s && s->AsString() && *s->AsString() == "authorized");
}

TEST(att_wait_gives_up_at_the_deadline) {
  Rig r;
  CHECK_TRUE(r.client.Init(r.Make(ConsentLevel::kAnonymous, 2)).ok);
  r.clock.AdvanceSeconds(1);
  r.client.Tick();
  CHECK_EQ(r.Labels(), std::string("session_start"));
  r.clock.AdvanceSeconds(2);
  r.client.Tick();
  const auto msgs = [&] { r.client.Flush(); return SentMessages(r.http); }();
  CHECK_EQ(Labels(msgs), std::string("session_start,game_launch"));
  const Value* s = Prop(msgs, "game_launch", "att_status");
  CHECK_TRUE(s && s->AsString() && *s->AsString() == "notDetermined");
}

TEST(att_wait_zero_or_already_answered_sends_immediately) {
  Rig a;
  CHECK_TRUE(a.client.Init(a.Make(ConsentLevel::kAnonymous, 0)).ok);
  CHECK_EQ(a.Labels(), std::string("session_start,game_launch"));
  Rig b;
  b.att.att = 2;
  CHECK_TRUE(b.client.Init(b.Make(ConsentLevel::kAnonymous, 5)).ok);
  CHECK_EQ(b.Labels(), std::string("session_start,game_launch"));
}

TEST(att_wait_is_dropped_if_consent_goes_to_none) {
  Rig r;
  CHECK_TRUE(r.client.Init(r.Make(ConsentLevel::kAnonymous, 5)).ok);
  r.client.SetConsent(ConsentLevel::kNone);
  r.att.att = 3;
  r.client.Tick();
  CHECK_TRUE(r.Labels().find("game_launch") == std::string::npos);
}

TEST(erase_and_stop_drops_queued_events_and_identity) {
  Rig r;
  CHECK_TRUE(r.client.Init(r.Make(ConsentLevel::kFull, 0)).ok);
  r.client.Track("something");
  r.client.EraseAndStop();
  CHECK_EQ(static_cast<int>(r.client.consent()), static_cast<int>(ConsentLevel::kNone));
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));
  CHECK_TRUE(r.client.AnonymousId().empty());
  r.client.Track("after");
  CHECK_TRUE(r.Labels().find("something") == std::string::npos);
  CHECK_TRUE(r.Labels().find("after") == std::string::npos);
}

TEST(erase_and_stop_at_none_clears_the_att_file_and_ad_ids_from_an_earlier_launch) {
  Rig r;
  const std::string att_file = std::string(imtbl::audience::kRootDir) + "/att_status";
  CHECK_TRUE(r.client.Init(r.Make(ConsentLevel::kAnonymous, 0)).ok);
  CHECK_TRUE(r.files.Exists(att_file));
  r.client.Shutdown();
  CHECK_TRUE(r.client.Init(r.Make(ConsentLevel::kNone, 0)).ok);
  CHECK_TRUE(r.files.Exists(att_file));
  const int clears_before = r.att.clears;
  r.client.EraseAndStop();
  CHECK_TRUE(!r.files.Exists(att_file));
  CHECK_EQ(r.att.clears, clears_before + 1);
}

TEST(distribution_platform_detection) {
  using imtbl::audience::PickDistributionPlatform;
  CHECK_EQ(PickDistributionPlatform(false, {}), "");
  CHECK_EQ(PickDistributionPlatform(true, {"Game.exe"}), "steam");
  CHECK_EQ(PickDistributionPlatform(false, {"Game.exe", "-EpicPortal"}), "epic");
  CHECK_EQ(PickDistributionPlatform(false, {"-EPICAPP=abc"}), "epic");
  CHECK_EQ(PickDistributionPlatform(false, {"-epicenv=Prod"}), "epic");
  CHECK_EQ(PickDistributionPlatform(true, {"-EpicPortal"}), "epic");   // Epic wins, as in Unity
  CHECK_EQ(PickDistributionPlatform(false, {"-epicportalx", "-epicapp"}), "");  // exact forms only
}
