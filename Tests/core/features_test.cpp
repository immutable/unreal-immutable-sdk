#include "ImmutableAudienceCore/Distribution.h"
#include "check.h"
#include "fakes.h"

using namespace fakes;

namespace {

struct Rig {
  FakeFiles files;
  FakeClock clock;
  SeqIds ids;
  FakeHttp http;
  Client client{Client::Deps{clock, ids, files, http}};

  Config Make(ConsentLevel level) {
    Config c;
    c.publishable_key = "pk_test";
    c.consent = level;
    return c;
  }
  std::string Labels() {
    client.Flush();
    return fakes::Labels(SentMessages(http));
  }
};

}  // namespace

TEST(erase_and_stop_drops_queued_events_and_identity) {
  Rig r;
  CHECK_TRUE(r.client.Init(r.Make(ConsentLevel::kFull)).ok);
  r.client.Track("something");
  r.client.EraseAndStop();
  CHECK_EQ(static_cast<int>(r.client.consent()), static_cast<int>(ConsentLevel::kNone));
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));
  CHECK_TRUE(r.client.AnonymousId().empty());
  r.client.Track("after");
  CHECK_TRUE(r.Labels().find("something") == std::string::npos);
  CHECK_TRUE(r.Labels().find("after") == std::string::npos);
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
