// The setup self-check and the status.
#include "ImmutableAudienceCore/Attribution.h"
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
};

}  // namespace

TEST(diagnose_flags_settings_that_look_wrong) {
  Config c;
  CHECK_TRUE(Client::Diagnose(c).size() == 1);  // no key
  c.publishable_key = "pk";
  CHECK_TRUE(Client::Diagnose(c).empty());
  c.base_url = "http://localhost";
  c.consent = ConsentLevel::kFull;
  CHECK_EQ(Client::Diagnose(c).size(), std::size_t(2));  // http, Full default
  Rig r;
  Config bad;
  bad.publishable_key = "pk";
  bad.consent = ConsentLevel::kFull;
  CHECK_TRUE(r.client.Init(bad).ok);
  CHECK_EQ(r.client.GetStatus().warnings.size(), std::size_t(1));
}
