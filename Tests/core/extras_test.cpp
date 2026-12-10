// The setup self-check.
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
  int setup_lines = 0;
  bad.on_log = [&](const std::string& line) { if (line.rfind("setup: ", 0) == 0) ++setup_lines; };
  CHECK_TRUE(r.client.Init(bad).ok);
  CHECK_EQ(setup_lines, 1);  // with no warning callback the line falls back to the log
}

TEST(init_sends_each_setup_warning_to_the_warning_callback) {
  Rig r;
  Config bad;
  bad.publishable_key = "pk";
  bad.base_url = "http://localhost";
  bad.consent = ConsentLevel::kFull;
  bad.flush_size = kMaxBatchSize + 1;
  bad.enable_mobile_attribution = true;
  std::vector<std::string> warnings;
  int logged = 0;
  bad.on_warning = [&](const std::string& line) { warnings.push_back(line); };
  bad.on_log = [&](const std::string& line) { if (line.rfind("setup: ", 0) == 0) ++logged; };
  CHECK_TRUE(r.client.Init(bad).ok);
  CHECK_EQ(warnings.size(), Client::Diagnose(bad).size());
  CHECK_EQ(warnings.size(), std::size_t(4));
  const char* expected[] = {"https", "Full", "flush size", "no provider"};
  for (std::size_t i = 0; i < warnings.size(); ++i) {
    CHECK_TRUE(warnings[i].rfind("setup: ", 0) == 0);
    CHECK_TRUE(warnings[i].find(expected[i]) != std::string::npos);
  }
  CHECK_EQ(logged, 0);  // a warning callback receives them instead of the log
}
