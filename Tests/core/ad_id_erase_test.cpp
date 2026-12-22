// The cached advertising ID and install referrer (Android): deleted when consent drops below Full and on erase, with
// attribution on or off. A file the platform cannot delete is listed in the erase marker, never read, and deleted again
// later.
#include <algorithm>
#include <map>

#include "ImmutableAudienceCore/Attribution.h"
#include "check.h"
#include "fakes.h"

using namespace fakes;

namespace {

// The platform layer's cache: names to contents, and the names a delete cannot remove.
struct FakeAdIds : IAdIdStore {
  std::map<std::string, std::string> files;
  std::set<std::string> locked;
  std::vector<std::set<std::string>> calls;
  std::function<void()> on_delete;

  void Delete(const std::set<std::string>& names, std::set<std::string>* survivors) override {
    calls.push_back(names);
    if (on_delete) on_delete();
    for (const auto& n : names) {
      if (files.count(n) == 0) continue;
      if (locked.count(n) != 0) {
        survivors->insert(n);
      } else {
        files.erase(n);
      }
    }
  }
  bool Has(const std::string& n) const { return files.count(n) != 0; }
};

// Answers the way the platform provider does: the advertising ID is read in this launch and done at once, the referrer
// comes from the cache. Counts the reads.
struct CacheProvider : IAttributionProvider {
  explicit CacheProvider(FakeAdIds& cache) : cache_(cache) {}
  int gaid_reads = 0, referrer_reads = 0, refreshes = 0;
  int AttStatus() override { return -1; }
  std::optional<std::string> Idfa() override { return std::nullopt; }
  bool RegisterSkan() override { return false; }
  void Refresh() override { ++refreshes; }
  GaidRead ReadGaid() override {
    ++gaid_reads;
    return GaidRead::Done(GaidInfo{"GAID-1", false});
  }
  std::optional<std::string> InstallReferrer() override {
    ++referrer_reads;
    const auto it = cache_.files.find("install_referrer");
    if (it == cache_.files.end()) return std::nullopt;
    return it->second;
  }

 private:
  FakeAdIds& cache_;
};

struct Rig {
  FakeFiles files;
  FakeClock clock;
  SeqIds ids;
  FakeHttp http;
  FakeAdIds ads;
  CacheProvider provider{ads};
  std::vector<AudienceError> errors;
  std::vector<std::string> warnings;
  Client client{Client::Deps{clock, ids, files, http}};
  bool attribution = true;
  bool with_store = true;

  Config Make(ConsentLevel level) {
    Config c;
    c.publishable_key = "pk_test";
    c.consent = level;
    c.library_version = "0.1.0";
    c.jitter = [] { return 0.5; };
    c.on_error = [this](const AudienceError& e) { errors.push_back(e); };
    c.on_warning = [this](const std::string& w) { warnings.push_back(w); };
    c.enable_mobile_attribution = attribution;
    if (attribution) c.attribution = &provider;
    if (with_store) c.ad_id_store = &ads;
    return c;
  }
  void Init(ConsentLevel level) { CHECK_TRUE(client.Init(Make(level)).ok); }
  void Cache() {
    ads.files["gaid"] = "GAID-1\n0";
    ads.files["install_referrer"] = "utm_source=google";
  }
  std::vector<Value> Sent() {
    client.Flush();
    return SentMessages(http);
  }
  std::string LaunchProps() {
    for (const Value& m : Sent()) {
      if (Label(m) != "game_launch") continue;
      const Value* p = m.Find("properties");
      return p ? p->ToJson() : std::string();
    }
    return "<no game_launch>";
  }
};

bool Contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

std::string Marker(FakeFiles& f) {
  const auto it = f.files.find(kEraseMarkerFile);
  return it == f.files.end() ? std::string("<none>") : it->second;
}

int EraseErrors(const Rig& r) {
  return static_cast<int>(std::count_if(r.errors.begin(), r.errors.end(),
                                        [](const AudienceError& e) { return e.code == ErrorCode::kEraseFailed; }));
}

std::string LastEraseMessage(const Rig& r) {
  for (auto it = r.errors.rbegin(); it != r.errors.rend(); ++it) {
    if (it->code == ErrorCode::kEraseFailed) return it->message;
  }
  return std::string();
}

std::string FlagPath(const char* name) { return std::string(kRootDir) + "/" + name; }

}  // namespace

// Deleting

TEST(erase_and_stop_deletes_the_cached_ad_id_and_referrer) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.Cache();
  r.ads.files["gaid.tmp"] = "GAID-2\n0";
  r.client.EraseAndStop();
  CHECK_TRUE(r.ads.files.empty());
  CHECK_EQ(EraseErrors(r), 0);
  CHECK_EQ(Marker(r.files), std::string("<none>"));
  CHECK_TRUE(r.ads.calls.size() == 1 && r.ads.calls[0] == AdIdFileNames());
}

TEST(erase_and_stop_at_none_deletes_a_cache_left_by_an_earlier_launch_or_build) {
  Rig r;
  r.Init(ConsentLevel::kNone);
  r.Cache();
  r.ads.locked = {"install_referrer"};
  r.client.EraseAndStop();
  CHECK_TRUE(!r.ads.Has("gaid") && r.ads.Has("install_referrer"));
  CHECK_EQ(Marker(r.files), std::string("adid:install_referrer\n"));
  CHECK_EQ(EraseErrors(r), 1);
}

TEST(a_downgrade_below_full_deletes_the_cache_and_a_raise_to_full_keeps_a_new_one) {
  for (const ConsentLevel to : {ConsentLevel::kAnonymous, ConsentLevel::kNone}) {
    Rig r;
    r.Init(ConsentLevel::kFull);
    r.Cache();
    r.client.SetConsent(to);
    CHECK_TRUE(r.ads.files.empty());
    CHECK_EQ(EraseErrors(r), 0);
  }
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.Cache();
  r.client.SetConsent(ConsentLevel::kFull);  // a raise deletes nothing
  CHECK_TRUE(r.ads.Has("gaid") && r.ads.Has("install_referrer"));
  CHECK_TRUE(r.ads.calls.empty());
}

TEST(attribution_off_still_deletes_what_an_earlier_build_cached) {
  Rig r;
  r.attribution = false;
  r.Init(ConsentLevel::kFull);
  r.Cache();
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.ads.files.empty());
  r.Cache();
  r.client.EraseAndStop();
  CHECK_TRUE(r.ads.files.empty());
  CHECK_EQ(EraseErrors(r), 0);
}

TEST(attribution_off_lists_a_file_it_cannot_delete_and_never_reads_it) {
  Rig r;
  r.attribution = false;
  r.Init(ConsentLevel::kFull);
  r.Cache();
  r.ads.locked = {"gaid"};
  r.client.EraseAndStop();
  CHECK_EQ(Marker(r.files), std::string("adid:gaid\n"));
  CHECK_EQ(EraseErrors(r), 1);
  CHECK_EQ(r.provider.gaid_reads + r.provider.referrer_reads, 0);
}

TEST(no_store_means_nothing_to_clear_and_nothing_to_report) {
  Rig r;
  r.with_store = false;
  r.Init(ConsentLevel::kFull);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.client.EraseAndStop();
  CHECK_EQ(EraseErrors(r), 0);
  CHECK_EQ(Marker(r.files), std::string("<none>"));
}

// Files that stay

TEST(a_stuck_gaid_is_listed_and_erase_and_stop_reports_it_once) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.Cache();
  r.ads.locked = {"gaid"};
  r.client.EraseAndStop();
  CHECK_EQ(Marker(r.files), std::string("adid:gaid\n"));
  CHECK_EQ(EraseErrors(r), 1);
  CHECK_TRUE(Contains(LastEraseMessage(r), "cached advertising ID files"));
  CHECK_TRUE(r.ads.Has("gaid") && !r.ads.Has("install_referrer"));  // the one that could go, went
}

TEST(a_stuck_unfinished_write_is_listed_too) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.ads.files["gaid.tmp"] = "GAID-2\n0";
  r.ads.files["install_referrer.tmp"] = "utm_source=x";
  r.ads.locked = {"gaid.tmp", "install_referrer.tmp"};
  r.client.EraseAndStop();
  CHECK_EQ(Marker(r.files), std::string("adid:gaid.tmp\nadid:install_referrer.tmp\n"));
  CHECK_EQ(EraseErrors(r), 1);
}

TEST(erase_and_stop_counts_ad_id_identity_and_queue_survivors_in_one_error) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.Cache();
  r.client.Track("old_event");
  r.client.OnBackground();  // the event goes to disk
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
  r.ads.locked = {"gaid"};
  r.files.undeletable.insert(kIdentityFile);
  for (const auto& n : r.files.List(kQueueDir)) r.files.undeletable.insert(std::string(kQueueDir) + "/" + n);
  r.client.EraseAndStop();
  CHECK_EQ(EraseErrors(r), 1);
  const std::string message = LastEraseMessage(r);
  CHECK_TRUE(Contains(message, "the identity file"));
  CHECK_TRUE(Contains(message, "cached advertising ID files"));
  CHECK_TRUE(Contains(Marker(r.files), "identity\n") && Contains(Marker(r.files), "adid:gaid\n"));
}

TEST(a_downgrade_to_anonymous_records_a_stuck_ad_id_and_reports_it_once) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.Cache();
  r.ads.locked = {"gaid"};
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(Marker(r.files), std::string("adid:gaid\n"));
  CHECK_EQ(EraseErrors(r), 1);
  CHECK_TRUE(Contains(LastEraseMessage(r), "SetConsent(Anonymous)"));
  CHECK_TRUE(!r.ads.Has("install_referrer"));
  // The file is still there, so the next downgrade reports it again, once.
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(EraseErrors(r), 2);
  CHECK_EQ(Marker(r.files), std::string("adid:gaid\n"));
}

TEST(a_downgrade_to_none_reports_an_ad_id_and_an_identity_file_in_one_error) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.Cache();
  r.ads.locked = {"install_referrer"};
  r.files.undeletable.insert(kIdentityFile);
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(EraseErrors(r), 1);
  CHECK_TRUE(Contains(LastEraseMessage(r), "SetConsent(None)"));
  CHECK_TRUE(Contains(Marker(r.files), "identity\n") && Contains(Marker(r.files), "adid:install_referrer\n"));
}

// A listed file is never read

TEST(a_listed_gaid_is_never_read_or_sent_but_the_referrer_still_is) {
  Rig r;
  r.files.files[kEraseMarkerFile] = "adid:gaid\n";
  r.Cache();
  r.ads.locked = {"gaid"};
  r.Init(ConsentLevel::kFull);
  CHECK_EQ(r.provider.gaid_reads, 0);
  const std::string launch = r.LaunchProps();
  CHECK_TRUE(!Contains(launch, "gaid"));
  CHECK_TRUE(!Contains(launch, "GAID-1"));
  CHECK_EQ(r.provider.referrer_reads, 1);
  std::size_t referrers = 0;
  for (const Value& m : r.Sent()) referrers += Label(m) == "install_referrer_received" ? 1 : 0;
  CHECK_EQ(referrers, std::size_t(1));
  CHECK_EQ(EraseErrors(r), 1);  // the retry at Init could not delete it, and says so
}

TEST(a_listed_referrer_is_never_read_or_sent) {
  Rig r;
  r.files.files[kEraseMarkerFile] = "adid:install_referrer\n";
  r.Cache();
  r.ads.locked = {"install_referrer"};
  r.Init(ConsentLevel::kFull);
  CHECK_EQ(r.provider.referrer_reads, 0);
  for (const Value& m : r.Sent()) CHECK_TRUE(Label(m) != "install_referrer_received");
  CHECK_TRUE(Contains(r.LaunchProps(), "GAID-1"));
}

TEST(an_unknown_marker_hides_every_cache_file) {
  Rig r;
  r.files.files[kEraseMarkerFile] = "unknown\n";
  r.Cache();
  r.ads.locked = {"gaid", "install_referrer"};
  r.Init(ConsentLevel::kFull);
  CHECK_EQ(r.provider.gaid_reads + r.provider.referrer_reads, 0);
}

// Deleting again

TEST(init_deletes_a_listed_file_and_clears_the_marker) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.Cache();
  r.ads.locked = {"gaid"};
  r.client.EraseAndStop();
  r.client.Shutdown();
  CHECK_EQ(Marker(r.files), std::string("adid:gaid\n"));
  r.ads.locked.clear();
  r.errors.clear();
  r.ads.calls.clear();
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.ads.files.empty());
  CHECK_EQ(Marker(r.files), std::string("<none>"));
  CHECK_EQ(EraseErrors(r), 0);
  CHECK_TRUE(r.ads.calls.size() == 1 && r.ads.calls[0] == std::set<std::string>({"gaid"}));  // only what was listed
}

TEST(init_deletes_only_the_listed_names_so_a_good_cache_survives) {
  Rig r;
  r.files.files[kEraseMarkerFile] = "adid:gaid.tmp\n";
  r.Cache();
  r.ads.files["gaid.tmp"] = "GAID-2\n0";
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(!r.ads.Has("gaid.tmp"));
  CHECK_TRUE(r.ads.Has("gaid") && r.ads.Has("install_referrer"));
  CHECK_TRUE(Contains(r.LaunchProps(), "GAID-1"));
}

TEST(init_that_still_cannot_delete_a_file_keeps_it_listed_and_reports_it) {
  Rig r;
  r.files.files[kEraseMarkerFile] = "adid:gaid\n";
  r.Cache();
  r.ads.locked = {"gaid"};
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(Marker(r.files), std::string("adid:gaid\n"));
  CHECK_EQ(EraseErrors(r), 1);
}

TEST(raising_consent_from_none_deletes_a_listed_file_first) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.Cache();
  r.ads.locked = {"gaid"};
  r.client.EraseAndStop();
  CHECK_EQ(EraseErrors(r), 1);
  r.ads.locked.clear();
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(!r.ads.Has("gaid"));
  CHECK_EQ(Marker(r.files), std::string("<none>"));
  CHECK_EQ(EraseErrors(r), 1);  // no new error: the retry worked
}

TEST(raising_consent_from_none_with_the_file_still_locked_reports_again) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.Cache();
  r.ads.locked = {"gaid"};
  r.client.EraseAndStop();
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(EraseErrors(r), 2);
  CHECK_EQ(Marker(r.files), std::string("adid:gaid\n"));
}

// The list

TEST(the_ad_id_list_survives_the_unknown_entry_an_erase_writes_first) {
  Rig r;
  r.files.files[kEraseMarkerFile] = "adid:gaid\n";
  r.Cache();
  r.ads.locked = {"gaid"};
  r.Init(ConsentLevel::kAnonymous);
  r.errors.clear();
  std::string while_deleting;
  r.ads.on_delete = [&] { while_deleting = Marker(r.files); };
  r.client.EraseAndStop();
  CHECK_TRUE(Contains(while_deleting, "unknown\n") && Contains(while_deleting, "adid:gaid\n"));
  CHECK_EQ(Marker(r.files), std::string("adid:gaid\n"));
}

TEST(an_ad_id_list_that_could_not_be_saved_is_merged_back_from_memory) {
  FakeFiles files;
  EraseMarkerStore store(files);
  EraseMarker m;
  m.adid_files = {"gaid", "install_referrer.tmp"};
  files.fail_writes = true;
  CHECK_TRUE(!store.Save(m));
  const std::optional<EraseMarker> loaded = store.Load();
  CHECK_TRUE(loaded.has_value() && loaded->adid_files == m.adid_files);
  files.fail_writes = false;
  CHECK_TRUE(store.Save(m));
  CHECK_EQ(files.files[kEraseMarkerFile], std::string("adid:gaid\nadid:install_referrer.tmp\n"));
  CHECK_TRUE(store.Save(EraseMarker()));  // an empty list deletes the file
  CHECK_TRUE(!files.Exists(kEraseMarkerFile));
}

TEST(a_name_in_the_marker_that_is_not_one_of_the_four_is_never_used) {
  FakeFiles files;
  EraseMarkerStore store(files);
  files.files[kEraseMarkerFile] = "adid:gaid\nadid:../identity\nadid:C:\\x\nadid:queue/1.json\nadid:erase_pending\nadid:\n";
  const std::optional<EraseMarker> m = store.Load();
  CHECK_TRUE(m.has_value());
  CHECK_TRUE(m->unknown);  // a line that is not an entry means the list cannot be trusted
  CHECK_TRUE(m->adid_files == std::set<std::string>({"gaid"}));

  Rig r;
  r.files.files[kEraseMarkerFile] = "adid:../identity\nadid:gaid\n";
  r.Cache();
  r.Init(ConsentLevel::kFull);
  for (const auto& call : r.ads.calls) {
    for (const auto& n : call) CHECK_EQ(AdIdFileNames().count(n), std::size_t(1));
  }
  CHECK_TRUE(r.ads.files.empty());  // unknown: every known name is deleted
}

// The flag files

TEST(erase_and_stop_removes_the_attribution_flags_and_a_downgrade_keeps_the_referrer_flag) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.files.files[FlagPath("install_referrer_sent")] = "1";
  r.files.files[FlagPath("skan_registered")] = "1";
  r.files.files[FlagPath("att_status")] = "3";
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.files.Exists(FlagPath("install_referrer_sent")));  // kept, so the event is not sent again
  CHECK_TRUE(r.files.Exists(FlagPath("skan_registered")));
  CHECK_TRUE(r.files.Exists(FlagPath("att_status")));
  r.client.EraseAndStop();
  CHECK_TRUE(!r.files.Exists(FlagPath("install_referrer_sent")));
  CHECK_TRUE(!r.files.Exists(FlagPath("skan_registered")));
  CHECK_TRUE(!r.files.Exists(FlagPath("att_status")));
}

TEST(erase_and_stop_removes_the_flags_with_attribution_off_and_at_none) {
  Rig r;
  r.attribution = false;
  r.Init(ConsentLevel::kNone);
  r.files.files[FlagPath("install_referrer_sent")] = "1";
  r.client.EraseAndStop();
  CHECK_TRUE(!r.files.Exists(FlagPath("install_referrer_sent")));
}

TEST(the_referrer_event_is_sent_again_after_an_erase_but_not_after_a_downgrade) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  r.Cache();
  r.client.Shutdown();
  r.Init(ConsentLevel::kFull);  // the second launch sends it
  std::size_t first = 0;
  for (const Value& m : r.Sent()) first += Label(m) == "install_referrer_received" ? 1 : 0;
  CHECK_EQ(first, std::size_t(1));
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.client.SetConsent(ConsentLevel::kFull);
  r.Cache();
  r.client.Shutdown();
  r.http.requests.clear();
  r.Init(ConsentLevel::kFull);
  for (const Value& m : r.Sent()) CHECK_TRUE(Label(m) != "install_referrer_received");
  r.client.EraseAndStop();
  r.client.SetConsent(ConsentLevel::kFull);
  r.Cache();
  r.client.Shutdown();
  r.http.requests.clear();
  r.Init(ConsentLevel::kFull);
  std::size_t again = 0;
  for (const Value& m : r.Sent()) again += Label(m) == "install_referrer_received" ? 1 : 0;
  CHECK_EQ(again, std::size_t(1));
}
