#include "ImmutableAudienceCore/Attribution.h"
#include "check.h"
#include "fakes.h"

using namespace fakes;

namespace {

struct FakeProvider : IAttributionProvider {
  int att = -1;
  std::optional<std::string> idfa;
  std::optional<GaidInfo> gaid;
  std::optional<std::string> referrer;
  bool skan_ok = true;
  int refreshes = 0;
  void Refresh() override { ++refreshes; }
  int skan_calls = 0, idfa_calls = 0, gaid_calls = 0, referrer_calls = 0, clears = 0;
  int AttStatus() override { return att; }
  std::optional<std::string> Idfa() override { ++idfa_calls; return idfa; }
  std::optional<GaidInfo> CachedGaid() override { ++gaid_calls; return gaid; }
  std::optional<std::string> InstallReferrer() override { ++referrer_calls; return referrer; }
  bool RegisterSkan() override { ++skan_calls; return skan_ok; }
  struct SkanUpdate { int fine; SkanCoarse coarse; bool lock; };
  std::vector<SkanUpdate> skan_updates;
  bool UpdateSkan(int fine, SkanCoarse coarse, bool lock) override { skan_updates.push_back({fine, coarse, lock}); return true; }
  void ClearAdIds() override { ++clears; }
};

std::string Prop(const Value& v, const char* key) {
  const Value* f = v.Find(key);
  const std::string* s = f ? f->AsString() : nullptr;
  return s ? *s : std::string("<none>");
}

}  // namespace

TEST(attribution_none_consent_reads_nothing) {
  FakeFiles files;
  FakeProvider p;
  p.att = 3;
  p.idfa = "IDFA";
  Attribution a(files, p);
  CHECK_TRUE(!a.LaunchProperties(ConsentLevel::kNone).IsNonEmptyObject());
  CHECK_EQ(p.skan_calls + p.idfa_calls + p.gaid_calls, 0);
}

TEST(attribution_anonymous_sends_att_status_and_skan_but_no_ad_ids) {
  FakeFiles files;
  FakeProvider p;
  p.att = 3;
  p.idfa = "IDFA";
  p.gaid = GaidInfo{"GAID", false};
  Attribution a(files, p);
  const Value v = a.LaunchProperties(ConsentLevel::kAnonymous);
  CHECK_EQ(Prop(v, "att_status"), "authorized");
  CHECK_TRUE(v.Find("skan_registered") != nullptr);
  CHECK_TRUE(v.Find("idfa") == nullptr && v.Find("gaid") == nullptr && v.Find("gaid_limit_ad_tracking") == nullptr);
  CHECK_EQ(p.idfa_calls + p.gaid_calls + p.refreshes, 0);  // never even asked, nothing fetched
  CHECK_TRUE(!a.InstallReferrerProperties(ConsentLevel::kAnonymous).has_value());
  CHECK_EQ(p.referrer_calls, 0);
}

TEST(attribution_full_sends_idfa_only_when_authorized) {
  FakeFiles files;
  FakeProvider p;
  p.idfa = "IDFA";
  Attribution a(files, p);
  p.att = 2;
  CHECK_TRUE(a.LaunchProperties(ConsentLevel::kFull).Find("idfa") == nullptr);
  CHECK_EQ(p.idfa_calls, 0);
  p.att = 3;
  CHECK_EQ(Prop(a.LaunchProperties(ConsentLevel::kFull), "idfa"), "IDFA");
  CHECK_EQ(p.refreshes, 2);  // Full refreshes for next launch
}

TEST(attribution_skan_registers_once_and_only_on_success) {
  FakeFiles files;
  FakeProvider p;
  p.att = 0;
  p.skan_ok = false;
  Attribution a(files, p);
  CHECK_TRUE(a.LaunchProperties(ConsentLevel::kFull).Find("skan_registered") == nullptr);
  p.skan_ok = true;
  CHECK_TRUE(a.LaunchProperties(ConsentLevel::kFull).Find("skan_registered") != nullptr);
  CHECK_TRUE(a.LaunchProperties(ConsentLevel::kFull).Find("skan_registered") == nullptr);
  CHECK_EQ(p.skan_calls, 2);
}

TEST(attribution_android_gaid_respects_limit_ad_tracking) {
  FakeFiles files;
  FakeProvider p;
  Attribution a(files, p);
  p.gaid = GaidInfo{"GAID", false};
  Value v = a.LaunchProperties(ConsentLevel::kFull);
  CHECK_EQ(Prop(v, "gaid"), "GAID");
  CHECK_TRUE(v.Find("att_status") == nullptr);  // not iOS
  p.gaid = GaidInfo{"STALE-GAID", true};
  v = a.LaunchProperties(ConsentLevel::kFull);
  CHECK_TRUE(v.Find("gaid") == nullptr);  // raw ID never ships under limit-ad-tracking
  CHECK_TRUE(v.Find("gaid_limit_ad_tracking") != nullptr);
}

TEST(attribution_install_referrer_is_sent_once_per_install) {
  FakeFiles files;
  FakeProvider p;
  p.referrer = "utm_source=google";
  Attribution a(files, p);
  CHECK_TRUE(!a.InstallReferrerProperties(ConsentLevel::kAnonymous).has_value());
  auto first = a.InstallReferrerProperties(ConsentLevel::kFull);
  CHECK_TRUE(first.has_value());
  CHECK_EQ(Prop(*first, "install_referrer"), "utm_source=google");
  CHECK_TRUE(!a.InstallReferrerProperties(ConsentLevel::kFull).has_value());
  // Dropping consent and raising it again must not resend.
  a.OnConsentChanged(ConsentLevel::kNone);
  CHECK_TRUE(!a.InstallReferrerProperties(ConsentLevel::kFull).has_value());
}

TEST(attribution_tracking_change_needs_a_baseline_then_reports_transitions) {
  FakeFiles files;
  FakeProvider p;
  p.idfa = "IDFA";
  Attribution a(files, p);
  p.att = 0;
  CHECK_TRUE(!a.TrackingChange(ConsentLevel::kFull).has_value());  // baseline
  CHECK_TRUE(!a.TrackingChange(ConsentLevel::kFull).has_value());  // unchanged
  p.att = 3;
  auto c = a.TrackingChange(ConsentLevel::kFull);
  CHECK_TRUE(c.has_value());
  CHECK_EQ(Prop(*c, "previous_status"), "notDetermined");
  CHECK_EQ(Prop(*c, "new_status"), "authorized");
  CHECK_EQ(Prop(*c, "idfa"), "IDFA");
  p.att = 2;
  // Anonymous gets the transition but never the IDFA.
  p.att = 3;
  c = a.TrackingChange(ConsentLevel::kAnonymous, 2);
  CHECK_TRUE(c.has_value() && c->Find("idfa") == nullptr);
  CHECK_TRUE(!a.TrackingChange(ConsentLevel::kNone, 1).has_value());
  CHECK_TRUE(!a.TrackingChange(ConsentLevel::kFull, 9).has_value());  // out of range
}

TEST(attribution_consent_below_full_clears_cached_ad_ids) {
  FakeFiles files;
  FakeProvider p;
  Attribution a(files, p);
  a.OnConsentChanged(ConsentLevel::kFull);
  CHECK_EQ(p.clears, 0);
  a.OnConsentChanged(ConsentLevel::kAnonymous);
  a.OnConsentChanged(ConsentLevel::kNone);
  CHECK_EQ(p.clears, 2);
}

TEST(client_merges_attribution_into_game_launch_only_when_enabled) {
  for (const bool enabled : {false, true}) {
    FakeFiles files;
    FakeClock clock;
    SeqIds ids;
    FakeHttp http;
    FakeProvider p;
    p.att = 3;
    Client client{Client::Deps{clock, ids, files, http}};
    Config c;
    c.publishable_key = "pk_test";
    c.consent = ConsentLevel::kAnonymous;
    c.enable_mobile_attribution = enabled;
    c.attribution = &p;
    CHECK_TRUE(client.Init(c).ok);
    client.Flush();
    bool saw = false;
    for (const Value& m : SentMessages(http)) {
      if (Label(m) != "game_launch") continue;
      const Value* props = m.Find("properties");
      saw = props && props->Find("att_status") != nullptr;
    }
    CHECK_EQ(saw, enabled);
    if (!enabled) CHECK_EQ(p.skan_calls, 0);
  }
}

TEST(skan_update_follows_consent_and_validates_its_arguments) {
  FakeFiles files;
  FakeProvider p;
  Attribution a(files, p);
  CHECK_TRUE(a.UpdateSkan(ConsentLevel::kNone, 10, SkanCoarse::kNone, false).ok);
  CHECK_EQ(p.skan_updates.size(), std::size_t(0));  // nothing at None
  CHECK_TRUE(a.UpdateSkan(ConsentLevel::kAnonymous, 10, SkanCoarse::kHigh, true).ok);  // no identifier involved
  CHECK_TRUE(a.UpdateSkan(ConsentLevel::kFull, 63, SkanCoarse::kNone, false).ok);
  CHECK_EQ(p.skan_updates.size(), std::size_t(2));
  CHECK_EQ(p.skan_updates[0].fine, 10);
  CHECK_TRUE(p.skan_updates[0].coarse == SkanCoarse::kHigh && p.skan_updates[0].lock);
  CHECK_TRUE(!a.UpdateSkan(ConsentLevel::kFull, 64, SkanCoarse::kNone, false).ok);
  CHECK_TRUE(!a.UpdateSkan(ConsentLevel::kFull, -1, SkanCoarse::kNone, false).ok);
  CHECK_TRUE(!a.UpdateSkan(ConsentLevel::kFull, 5, SkanCoarse::kNone, true).ok);  // a lock needs a coarse value
  CHECK_EQ(p.skan_updates.size(), std::size_t(2));  // rejected values never reach the platform
}
