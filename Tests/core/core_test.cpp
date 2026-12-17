#include <cmath>
#include <limits>
#include "check.h"
#include "fakes.h"

using namespace fakes;

// Value

TEST(value_roundtrips_nested_documents) {
  const std::string src = R"({"a":[1,2.5,true,null,"x\n"],"b":{"c":"d"},"e":-7})";
  Value v;
  CHECK_TRUE(Value::Parse(src, &v));
  CHECK_EQ(v.ToJson(), std::string(R"({"a":[1,2.5,true,null,"x\n"],"b":{"c":"d"},"e":-7})"));
}

TEST(value_rejects_malformed_json) {
  Value v;
  for (const char* bad : {"", "{", "[1,]", "{\"a\":}", "nul", "\"unterminated", "{\"a\":1}x", "01", "1.", "\"\\q\"", "[1 2]"}) {
    CHECK_TRUE(!Value::Parse(bad, &v));
  }
  CHECK_TRUE(!Value::Parse(std::string(100, '[') + std::string(100, ']'), &v));  // too deep
}

TEST(value_decodes_unicode_escapes_and_surrogate_pairs) {
  Value v;
  CHECK_TRUE(Value::Parse(R"("\u00e9\ud83d\ude00")", &v));
  CHECK_EQ(*v.AsString(), std::string("\xC3\xA9\xF0\x9F\x98\x80"));
  CHECK_TRUE(!Value::Parse(R"("\ud83d")", &v));  // lone high surrogate
}

TEST(value_formats_doubles_shortest) {
  CHECK_EQ(Value(0.1).ToJson(), std::string("0.1"));
  CHECK_EQ(Value(1.5).ToJson(), std::string("1.5"));
}

TEST(value_set_replaces_existing_key) {
  Value o = Value::MakeObject();
  o.Set("k", 1).Set("k", 2);
  CHECK_EQ(o.ToJson(), std::string(R"({"k":2})"));
}

// Stores

TEST(consent_store_roundtrips_and_ignores_garbage) {
  FakeFiles f;
  ConsentStore s(f);
  CHECK_TRUE(!s.Load().has_value());
  s.Save(ConsentLevel::kFull);
  CHECK_TRUE(s.Load() == ConsentLevel::kFull);
  f.files[kConsentFile] = "7";
  CHECK_TRUE(!s.Load().has_value());
}

TEST(identity_persists_ids_across_instances) {
  FakeFiles f;
  SeqIds ids;
  IdentityStore a(f, ids);
  const std::string anon = a.AnonymousId(ConsentLevel::kAnonymous);
  const std::string device = a.DeviceId(ConsentLevel::kAnonymous);
  CHECK_TRUE(!anon.empty() && !device.empty() && anon != device);
  IdentityStore b(f, ids);
  CHECK_EQ(b.AnonymousId(ConsentLevel::kAnonymous), anon);
  CHECK_EQ(b.DeviceId(ConsentLevel::kAnonymous), device);
}

TEST(identity_is_empty_at_consent_none) {
  FakeFiles f;
  SeqIds ids;
  IdentityStore s(f, ids);
  CHECK_EQ(s.AnonymousId(ConsentLevel::kNone), std::string());
  CHECK_TRUE(f.files.empty());
}

TEST(identity_rotate_keeps_device_id_and_reset_wipes_both) {
  FakeFiles f;
  SeqIds ids;
  IdentityStore s(f, ids);
  const std::string anon = s.AnonymousId(ConsentLevel::kFull);
  const std::string device = s.DeviceId(ConsentLevel::kFull);
  s.RotateAnonymous();
  CHECK_TRUE(s.AnonymousId(ConsentLevel::kFull) != anon);
  CHECK_EQ(s.DeviceId(ConsentLevel::kFull), device);
  s.Reset();
  CHECK_TRUE(!f.Exists(kIdentityFile));
  CHECK_TRUE(s.DeviceId(ConsentLevel::kFull) != device);
}

TEST(identity_migrates_legacy_plain_uuid_file) {
  FakeFiles f;
  SeqIds ids;
  f.files[kIdentityFile] = "legacy-anon\n";
  IdentityStore s(f, ids);
  CHECK_EQ(s.AnonymousId(ConsentLevel::kAnonymous), std::string("legacy-anon"));
  CHECK_TRUE(!s.DeviceId(ConsentLevel::kAnonymous).empty());
  CHECK_TRUE(f.files[kIdentityFile].find("deviceId") != std::string::npos);
}

TEST(identity_is_read_from_the_tmp_file_when_only_that_is_left) {
  FakeFiles f;
  SeqIds ids;
  f.files[std::string(kIdentityFile) + ".tmp"] = R"({"anonymousId":"anon-tmp","deviceId":"device-tmp"})";
  IdentityStore peek(f, ids);
  CHECK_EQ(peek.Peek(), std::string("anon-tmp"));
  IdentityStore s(f, ids);
  CHECK_EQ(s.AnonymousId(ConsentLevel::kAnonymous), std::string("anon-tmp"));
  CHECK_EQ(s.DeviceId(ConsentLevel::kAnonymous), std::string("device-tmp"));
  IdentityStore r(f, ids);
  r.RotateAnonymous();
  CHECK_EQ(r.DeviceId(ConsentLevel::kAnonymous), std::string("device-tmp"));
  CHECK_TRUE(r.AnonymousId(ConsentLevel::kAnonymous) != "anon-tmp");
}

TEST(identity_ignores_a_half_written_tmp_file) {
  FakeFiles f;
  SeqIds ids;
  f.files[std::string(kIdentityFile) + ".tmp"] = R"({"anonymousId":"anon-tm)";
  IdentityStore peek(f, ids);
  CHECK_TRUE(peek.Peek().empty());
  IdentityStore s(f, ids);
  const std::string anon = s.AnonymousId(ConsentLevel::kAnonymous);
  CHECK_TRUE(!anon.empty() && anon.find("anon-tm") == std::string::npos);
  f.files.erase(kIdentityFile);
  f.files[std::string(kIdentityFile) + ".tmp"] = R"({"anonymousId":"anon-only"})";
  IdentityStore partial(f, ids);
  CHECK_TRUE(partial.Peek().empty());
}

TEST(identity_prefers_a_whole_tmp_file_over_the_main_file) {
  FakeFiles f;
  SeqIds ids;
  f.files[kIdentityFile] = R"({"anonymousId":"anon-main","deviceId":"device-main"})";
  f.files[std::string(kIdentityFile) + ".tmp"] = R"({"anonymousId":"anon-tmp","deviceId":"device-tmp"})";
  IdentityStore peek(f, ids);
  CHECK_EQ(peek.Peek(), std::string("anon-tmp"));
  IdentityStore s(f, ids);
  CHECK_EQ(s.AnonymousId(ConsentLevel::kAnonymous), std::string("anon-tmp"));
  CHECK_EQ(s.DeviceId(ConsentLevel::kAnonymous), std::string("device-tmp"));
}

TEST(identity_ignores_a_torn_tmp_file_and_reads_the_main_file) {
  for (const char* torn : {"", R"({"anonymousId":"anon-tm)", R"({"anonymousId":"anon-tmp"})",
                           R"({"anonymousId":"anon-tmp","deviceId":""})", R"({"anonymousId":"","deviceId":"device-tmp"})",
                           "anon-tmp"}) {
    FakeFiles f;
    SeqIds ids;
    f.files[kIdentityFile] = R"({"anonymousId":"anon-main","deviceId":"device-main"})";
    f.files[std::string(kIdentityFile) + ".tmp"] = torn;
    IdentityStore peek(f, ids);
    CHECK_EQ(peek.Peek(), std::string("anon-main"));
    IdentityStore s(f, ids);
    CHECK_EQ(s.AnonymousId(ConsentLevel::kAnonymous), std::string("anon-main"));
    CHECK_EQ(s.DeviceId(ConsentLevel::kAnonymous), std::string("device-main"));
  }
}

TEST(an_id_change_whose_replace_failed_is_still_read_at_the_next_start) {
  FakeFiles f;
  SeqIds ids;
  IdentityStore s(f, ids);
  const std::string device = s.DeviceId(ConsentLevel::kFull);
  const std::string old_anon = s.AnonymousId(ConsentLevel::kFull);
  f.fail_replaces = true;
  s.RotateAnonymous();
  const std::string new_anon = s.AnonymousId(ConsentLevel::kFull);
  CHECK_TRUE(new_anon != old_anon);
  IdentityStore next(f, ids);
  CHECK_EQ(next.AnonymousId(ConsentLevel::kFull), new_anon);
  CHECK_EQ(next.DeviceId(ConsentLevel::kFull), device);
}

TEST(the_version_tracker_reads_only_the_main_file) {
  FakeFiles f;
  f.files[kAppVersionFile] = "1.0";
  f.files[std::string(kAppVersionFile) + ".tmp"] = "1.1";
  std::string prev;
  CHECK_TRUE(VersionTracker(f).Observe("1.1", true, &prev) == LaunchKind::kUpdated);
  CHECK_EQ(prev, std::string("1.0"));
}

TEST(identity_reset_also_removes_a_leftover_tmp_file) {
  FakeFiles f;
  SeqIds ids;
  f.files[std::string(kIdentityFile) + ".tmp"] = R"({"anonymousId":"anon-tmp","deviceId":"device-tmp"})";
  IdentityStore s(f, ids);
  s.Reset();
  CHECK_TRUE(f.files.empty());
  IdentityStore after(f, ids);
  CHECK_TRUE(after.Peek().empty());
  CHECK_TRUE(after.AnonymousId(ConsentLevel::kAnonymous) != "anon-tmp");
}

TEST(identity_reset_reports_whether_the_files_are_gone) {
  FakeFiles f;
  SeqIds ids;
  IdentityStore s(f, ids);
  s.AnonymousId(ConsentLevel::kFull);
  f.files[std::string(kIdentityFile) + ".tmp"] = "{}";
  f.fail_removes = true;
  CHECK_TRUE(!s.Reset());
  f.fail_removes = false;
  CHECK_TRUE(s.Reset());
  CHECK_TRUE(f.files.empty());
  CHECK_TRUE(s.Reset());  // nothing left is a success
}

TEST(consent_clear_removes_the_saved_level_and_its_unfinished_write) {
  FakeFiles f;
  f.files[kConsentFile] = "2";
  f.files[std::string(kConsentFile) + ".tmp"] = "1";
  ConsentStore s(f);
  s.Clear();
  CHECK_TRUE(f.files.empty());
  CHECK_TRUE(!s.Load().has_value());
}

TEST(consent_sync_load_deletes_unfinished_writes_and_keeps_good_records) {
  FakeFiles f;
  FakeClock clock;
  ConsentSyncStore s(f, clock);
  const std::string good = s.Add(R"({"status":"none","anonymousId":"a"})");
  const std::string dir = std::string(kConsentSyncDir) + "/";
  f.files[dir + "00000000000000000001_000000.json.tmp"] = R"({"status":"none","anonymousId":"a"})";
  const auto pending = s.Load();
  CHECK_EQ(pending.size(), std::size_t(1));
  CHECK_EQ(pending[0].name, good);
  CHECK_EQ(f.List(kConsentSyncDir).size(), std::size_t(1));
}

TEST(rotating_without_a_device_id_removes_a_leftover_tmp_file) {
  FakeFiles f;
  SeqIds ids;
  f.files[kIdentityFile] = "legacy-uuid";
  f.files[std::string(kIdentityFile) + ".tmp"] = R"({"anonymousId":"anon-tm)";
  IdentityStore s(f, ids);
  s.RotateAnonymous();
  CHECK_TRUE(f.files.empty());
}

TEST(consent_is_read_from_the_tmp_file_when_only_that_is_left) {
  FakeFiles f;
  f.files[std::string(kConsentFile) + ".tmp"] = "2";
  ConsentStore s(f);
  CHECK_TRUE(s.Load() == ConsentLevel::kFull);
}

TEST(consent_prefers_a_whole_tmp_file_over_the_main_file) {
  struct Case {
    const char *main_text, *tmp_text;
    ConsentLevel expected;
  };
  for (const Case& c : {Case{"2", "1", ConsentLevel::kAnonymous}, Case{"2", "0", ConsentLevel::kNone},
                        Case{"1", "0\n", ConsentLevel::kNone}, Case{"0", "2", ConsentLevel::kFull}}) {
    FakeFiles f;
    f.files[kConsentFile] = c.main_text;
    f.files[std::string(kConsentFile) + ".tmp"] = c.tmp_text;
    CHECK_TRUE(ConsentStore(f).Load() == c.expected);
  }
}

TEST(consent_ignores_a_torn_tmp_file_and_reads_the_main_file) {
  for (const char* torn : {"", "x", "7", "12"}) {
    FakeFiles f;
    f.files[kConsentFile] = "2";
    f.files[std::string(kConsentFile) + ".tmp"] = torn;
    CHECK_TRUE(ConsentStore(f).Load() == ConsentLevel::kFull);
  }
}

TEST(a_downgrade_whose_replace_failed_is_still_read_at_the_next_start) {
  FakeFiles f;
  ConsentStore s(f);
  CHECK_TRUE(s.Save(ConsentLevel::kFull));
  f.fail_replaces = true;
  CHECK_TRUE(!s.Save(ConsentLevel::kAnonymous));
  CHECK_EQ(f.files[kConsentFile], std::string("2"));
  CHECK_TRUE(ConsentStore(f).Load() == ConsentLevel::kAnonymous);
  f.fail_replaces = false;
  CHECK_TRUE(s.Save(ConsentLevel::kFull));  // a later save that works takes the .tmp away
  CHECK_TRUE(!f.Exists(std::string(kConsentFile) + ".tmp"));
  CHECK_TRUE(ConsentStore(f).Load() == ConsentLevel::kFull);
}

TEST(write_in_place_overwrites_an_existing_file_and_never_creates_one) {
  FakeFiles f;
  CHECK_TRUE(!f.WriteInPlace("a/file", "1"));
  CHECK_TRUE(!f.Exists("a/file"));
  CHECK_TRUE(f.WriteAtomic("a/file", "2"));
  CHECK_TRUE(f.WriteInPlace("a/file", "1"));
  std::string out;
  CHECK_TRUE(f.ReadAll("a/file", &out) && out == "1");
  CHECK_TRUE(!f.Exists("a/file.tmp"));
  f.fail_next_writes = 1;
  CHECK_TRUE(!f.WriteInPlace("a/file", "0"));
  CHECK_TRUE(f.ReadAll("a/file", &out) && out == "1");
}

TEST(consent_overwrite_changes_the_main_file_only_when_there_is_one) {
  FakeFiles f;
  ConsentStore s(f);
  CHECK_TRUE(!s.TryOverwrite(ConsentLevel::kAnonymous));
  CHECK_TRUE(!f.Exists(kConsentFile));
  CHECK_TRUE(s.Save(ConsentLevel::kFull));
  CHECK_TRUE(s.TryOverwrite(ConsentLevel::kAnonymous));
  CHECK_EQ(f.files[kConsentFile], std::string("1"));
  CHECK_TRUE(s.Load() == ConsentLevel::kAnonymous);
}

TEST(identity_survives_failed_writes_in_memory) {
  FakeFiles f;
  f.fail_writes = true;
  SeqIds ids;
  IdentityStore s(f, ids);
  const std::string anon = s.AnonymousId(ConsentLevel::kAnonymous);
  CHECK_TRUE(!anon.empty());
  CHECK_EQ(s.AnonymousId(ConsentLevel::kAnonymous), anon);
}

TEST(version_tracker_detects_first_launch_update_and_prior_state) {
  FakeFiles f;
  VersionTracker t(f);
  std::string prev;
  CHECK_TRUE(t.Observe("1.0", false, &prev) == LaunchKind::kFirstLaunch);
  CHECK_TRUE(t.Observe("1.0", false, &prev) == LaunchKind::kNone);
  CHECK_TRUE(t.Observe("1.1", false, &prev) == LaunchKind::kUpdated);
  CHECK_EQ(prev, std::string("1.0"));
  FakeFiles g;
  VersionTracker u(g);
  CHECK_TRUE(u.Observe("2.0", true, &prev) == LaunchKind::kNone);  // existing player: recorded silently
  CHECK_TRUE(u.Observe("", false, &prev) == LaunchKind::kNone);
}

// Session

namespace {
struct SessionRig {
  FakeClock clock;
  SeqIds ids;
  std::vector<std::string> events;
  std::vector<Value> props;
  std::vector<std::optional<std::chrono::system_clock::time_point>> stamps;
  Session session{clock, ids, [this](const std::string& n, Value p, const std::string&,
                                      std::optional<std::chrono::system_clock::time_point> t) {
                    events.push_back(n);
                    props.push_back(std::move(p));
                    stamps.push_back(t);
                  }};
  std::string Joined() const {
    std::string s;
    for (const auto& e : events) s += (s.empty() ? "" : ",") + e;
    return s;
  }
};
}  // namespace

TEST(session_heartbeats_every_sixty_seconds) {
  SessionRig r;
  r.session.Start();
  r.clock.AdvanceSeconds(59);
  r.session.Tick();
  CHECK_EQ(r.Joined(), std::string("session_start"));
  r.clock.AdvanceSeconds(1);
  r.session.Tick();
  CHECK_EQ(r.Joined(), std::string("session_start,session_heartbeat"));
  CHECK_EQ(r.props.back().ToJson().find("\"duration_sec\":60") != std::string::npos, true);
}

TEST(session_duration_excludes_paused_time) {
  SessionRig r;
  r.session.Start();
  r.clock.AdvanceSeconds(100);
  r.session.Pause();
  r.clock.AdvanceSeconds(20);
  r.session.Resume();
  r.clock.AdvanceSeconds(10);
  r.session.End();
  CHECK_EQ(r.Joined(), std::string("session_start,session_end"));
  CHECK_TRUE(r.props.back().ToJson().find("\"duration_sec\":110") != std::string::npos);
}

TEST(session_pause_longer_than_thirty_seconds_rolls_the_session) {
  SessionRig r;
  r.session.Start();
  const std::string first = r.session.id();
  r.clock.AdvanceSeconds(10);
  r.session.Pause();
  const auto paused_at = r.clock.now;
  r.clock.AdvanceSeconds(31);
  r.session.Resume();
  CHECK_EQ(r.Joined(), std::string("session_start,session_end,session_start"));
  CHECK_TRUE(r.session.id() != first);
  CHECK_TRUE(r.stamps[1] == paused_at);  // session_end is backdated to when the pause began
}

TEST(session_heartbeat_is_skipped_while_paused_and_end_is_idempotent) {
  SessionRig r;
  r.session.Start();
  r.session.Pause();
  r.clock.AdvanceSeconds(120);
  r.session.Tick();
  CHECK_EQ(r.Joined(), std::string("session_start"));
  r.session.End();
  r.session.End();
  CHECK_EQ(r.Joined(), std::string("session_start,session_end"));
}

TEST(session_duration_never_goes_negative_when_clock_rewinds) {
  SessionRig r;
  r.session.Start();
  r.clock.AdvanceSeconds(-50);
  r.session.End();
  CHECK_TRUE(r.props.back().ToJson().find("\"duration_sec\":0") != std::string::npos);
}

// EventQueue

TEST(queue_drains_to_disk_and_reads_oldest_first) {
  FakeFiles f;
  FakeClock c;
  SeqIds ids;
  EventQueue q(f, c, ids, 20);
  for (int i = 0; i < 3; ++i) {
    Value v = Value::MakeObject();
    v.Set("n", i);
    q.Enqueue(v);
  }
  CHECK_EQ(q.InMemoryCount(), std::size_t(3));
  q.DrainToDisk();
  CHECK_EQ(q.DiskCount(), std::size_t(3));
  std::string all;
  for (const auto& name : q.ReadBatch(10)) {
    std::string json;
    q.ReadEvent(name, &json);
    all += json;
  }
  CHECK_EQ(all, std::string(R"({"n":0}{"n":1}{"n":2})"));
}

TEST(queue_caps_batches_at_the_maximum) {
  FakeFiles f;
  FakeClock c;
  SeqIds ids;
  EventQueue q(f, c, ids, 20);
  for (int i = 0; i < 150; ++i) q.Enqueue(Value::MakeObject());
  q.DrainToDisk();
  CHECK_EQ(q.ReadBatch(500).size(), std::size_t(100));
}

TEST(queue_drops_events_outside_the_accepted_timestamp_window) {
  FakeFiles f;
  FakeClock c;
  SeqIds ids;
  EventQueue q(f, c, ids, 20);
  q.Enqueue(Value::MakeObject());
  q.DrainToDisk();
  c.AdvanceSeconds(31LL * 24 * 3600);
  CHECK_EQ(q.ReadBatch(10).size(), std::size_t(0));
  CHECK_EQ(q.DiskCount(), std::size_t(0));  // stale file deleted, not just skipped
  // An event stamped more than 24 h ahead (device clock was badly skewed) is dropped too.
  q.Enqueue(Value::MakeObject());
  q.DrainToDisk();
  c.AdvanceSeconds(-25LL * 3600);
  CHECK_EQ(q.ReadBatch(10).size(), std::size_t(0));
  CHECK_EQ(q.DiskCount(), std::size_t(0));
}

TEST(queue_purge_clears_memory_and_disk) {
  FakeFiles f;
  FakeClock c;
  SeqIds ids;
  EventQueue q(f, c, ids, 20);
  q.Enqueue(Value::MakeObject());
  q.DrainToDisk();
  q.Enqueue(Value::MakeObject());
  q.PurgeAll();
  CHECK_EQ(q.InMemoryCount(), std::size_t(0));
  CHECK_EQ(q.DiskCount(), std::size_t(0));
}

TEST(queue_signals_when_the_disk_save_threshold_is_reached) {
  FakeFiles f;
  FakeClock c;
  SeqIds ids;
  EventQueue q(f, c, ids, 2);
  q.Enqueue(Value::MakeObject());
  CHECK_TRUE(!q.ShouldDrain());
  q.Enqueue(Value::MakeObject());
  CHECK_TRUE(q.ShouldDrain());
}

TEST(queue_cap_drops_the_oldest_events_first) {
  FakeFiles f;
  FakeClock c;
  SeqIds ids;
  EventQueue q(f, c, ids, 20, 5);
  for (int i = 0; i < 8; ++i) {
    Value v = Value::MakeObject();
    v.Set("n", i);
    q.Enqueue(v);
  }
  q.DrainToDisk();
  CHECK_EQ(q.DiskCount(), std::size_t(5));
  std::string all;
  for (const auto& name : q.ReadBatch(10)) {
    std::string json;
    q.ReadEvent(name, &json);
    all += json;
  }
  CHECK_EQ(all, std::string(R"({"n":3}{"n":4}{"n":5}{"n":6}{"n":7})"));

  // The cap holds across drains, and after deletes free room it counts correctly.
  Value v = Value::MakeObject();
  v.Set("n", 8);
  q.Enqueue(v);
  q.DrainToDisk();
  CHECK_EQ(q.DiskCount(), std::size_t(5));
  q.Delete(q.ReadBatch(2));
  CHECK_EQ(q.DiskCount(), std::size_t(3));
  for (int i = 9; i < 12; ++i) {
    Value w = Value::MakeObject();
    w.Set("n", i);
    q.Enqueue(w);
  }
  q.DrainToDisk();
  CHECK_EQ(q.DiskCount(), std::size_t(5));
}

TEST(json_has_no_nan_or_infinity) {
  Value o = Value::MakeObject();
  o.Set("n", std::nan("")).Set("i", std::numeric_limits<double>::infinity()).Set("ok", 0.5);
  CHECK_EQ(o.ToJson(), std::string("{\"n\":null,\"i\":null,\"ok\":0.5}"));
  Value parsed;
  CHECK_TRUE(!Value::Parse("{\"x\":1e999}", &parsed));  // would become infinity
}

TEST(truncate_caps_bytes_even_when_they_are_not_characters) {
  CHECK_EQ(Truncate("abcdef", 3), std::string("abc"));
  const std::string junk(1000, '\x80');  // continuation bytes only: never a character
  CHECK_TRUE(Truncate(junk, 10).size() <= 40);
}
