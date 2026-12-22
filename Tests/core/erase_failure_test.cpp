// A file a delete cannot remove (a locked file, say): the erase is reported, the file is never sent or reused, and it
// is deleted again later.
#include <algorithm>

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
  std::function<void(const AudienceError&)> also_on_error;
  std::function<void(const std::string&)> also_on_warning;
  Client client{Client::Deps{clock, ids, files, http}};

  Config Make(ConsentLevel level) {
    Config c;
    c.publishable_key = "pk_test";
    c.consent = level;
    c.library_version = "0.1.0";
    c.jitter = [] { return 0.5; };
    c.on_error = [this](const AudienceError& e) {
      errors.push_back(e);
      if (also_on_error) also_on_error(e);
    };
    c.on_warning = [this](const std::string& w) {
      warnings.push_back(w);
      if (also_on_warning) also_on_warning(w);
    };
    return c;
  }
  void Init(ConsentLevel level) { CHECK_TRUE(client.Init(Make(level)).ok); }
  // The bound turns a flush that never stops (the same stuck file sent again and again) into a failed check.
  void GoOnline() {
    http.handler = [this](const HttpRequest& q) {
      if (q.method == "POST" && ++online_posts > 200) return FakeHttp::NetworkError("sent in a loop");
      return FakeHttp::Status(200, "{}");
    };
    clock.AdvanceSeconds(600);  // past any backoff
  }
  int online_posts = 0;
  // Puts the events on disk without sending them: the network is down while they are written.
  void QueueOnDisk(std::initializer_list<const char*> names) {
    http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
    for (const char* n : names) client.Track(n);
    client.Flush();
    http.requests.clear();  // the failed attempt does not count as a send
    GoOnline();
  }
  std::string SentLabels() {
    client.Flush();
    return Labels(SentMessages(http));
  }
  std::size_t Posts() const {
    return static_cast<std::size_t>(std::count_if(http.requests.begin(), http.requests.end(),
                                                  [](const HttpRequest& q) { return q.method == "POST"; }));
  }
};

bool Contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

std::string QueuePath(const std::string& name) { return std::string(kQueueDir) + "/" + name; }

int EraseErrors(const Rig& r) {
  return static_cast<int>(std::count_if(r.errors.begin(), r.errors.end(),
                                        [](const AudienceError& e) { return e.code == ErrorCode::kEraseFailed; }));
}

int WarningsAbout(const Rig& r, const std::string& part) {
  return static_cast<int>(
      std::count_if(r.warnings.begin(), r.warnings.end(), [&](const std::string& w) { return Contains(w, part); }));
}

// What a locked file does: it stays, and a delete reports that.
void LockAllQueueFiles(FakeFiles& f) {
  for (const auto& n : f.List(kQueueDir)) f.undeletable.insert(QueuePath(n));
}

std::string Marker(FakeFiles& f) {
  const auto it = f.files.find(kEraseMarkerFile);
  return it == f.files.end() ? std::string("<none>") : it->second;
}

std::string LastEraseMessage(const Rig& r) {
  for (auto it = r.errors.rbegin(); it != r.errors.rend(); ++it) {
    if (it->code == ErrorCode::kEraseFailed) return it->message;
  }
  return std::string();
}

}  // namespace

// Queue files

TEST(erase_and_stop_does_not_upload_a_queue_file_it_could_not_delete_but_sends_new_events) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"old_event"});
  LockAllQueueFiles(r.files);
  const std::size_t stuck = r.files.List(kQueueDir).size();
  CHECK_TRUE(stuck > 0);
  r.client.EraseAndStop();
  CHECK_EQ(EraseErrors(r), 1);
  CHECK_TRUE(Contains(LastEraseMessage(r), "queued event files"));
  CHECK_EQ(r.files.List(kQueueDir).size(), stuck);  // still on disk
  CHECK_EQ(r.client.QueueSize(), std::size_t(0));
  r.client.Flush();
  r.client.OnBackground();
  CHECK_EQ(r.Posts(), std::size_t(0));
  // Opting back in tries again, and the game hears about it again. New events go out, the old ones never do.
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(EraseErrors(r), 2);
  r.client.Track("new_event");
  const std::string sent = r.SentLabels();
  CHECK_TRUE(Contains(sent, "new_event"));
  CHECK_TRUE(!Contains(sent, "old_event"));
  CHECK_EQ(r.files.List(kQueueDir).size(), stuck);
}

TEST(an_unfinished_queue_write_that_cannot_be_deleted_is_listed_and_deleted_later) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  const std::string tmp = "00000000000000000001_000000_00000000000040008000000000000001.json.tmp";
  r.files.files[QueuePath(tmp)] = "{\"half\":";
  r.files.undeletable.insert(QueuePath(tmp));
  r.client.EraseAndStop();
  CHECK_EQ(Marker(r.files), "queue:" + tmp + "\n");
  CHECK_EQ(EraseErrors(r), 1);
  r.client.Shutdown();
  r.files.undeletable.clear();
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(!r.files.Exists(QueuePath(tmp)));
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
}

TEST(only_the_files_the_marker_names_are_deleted_by_the_retry) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"kept_event"});
  r.client.Shutdown();
  const auto names = r.files.List(kQueueDir);
  CHECK_TRUE(names.size() > 1);
  r.files.files[kEraseMarkerFile] = "queue:" + names[0] + "\n";
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(!r.files.Exists(QueuePath(names[0])));
  for (std::size_t i = 1; i < names.size(); ++i) CHECK_TRUE(r.files.Exists(QueuePath(names[i])));
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
  CHECK_EQ(EraseErrors(r), 0);
  CHECK_TRUE(Contains(r.SentLabels(), "kept_event"));
}

TEST(the_marker_and_its_files_survive_to_the_next_launch_and_the_retry_deletes_them_once_unlocked) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"old_event"});
  const std::string old_anon = r.client.AnonymousId();
  LockAllQueueFiles(r.files);
  r.files.undeletable.insert(kIdentityFile);
  r.client.EraseAndStop();
  CHECK_EQ(EraseErrors(r), 1);
  const std::string marker = Marker(r.files);
  CHECK_TRUE(Contains(marker, "identity\n"));
  CHECK_TRUE(Contains(marker, "queue:"));
  CHECK_TRUE(!Contains(marker, "unknown"));
  r.client.Shutdown();

  r.Init(ConsentLevel::kAnonymous);  // still locked: the game is told once more
  CHECK_EQ(EraseErrors(r), 2);
  CHECK_EQ(Marker(r.files), marker);
  r.client.Shutdown();

  r.files.undeletable.clear();
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(EraseErrors(r), 2);  // nothing new to report
  CHECK_TRUE(r.files.List(kQueueDir).empty());
  CHECK_TRUE(!r.files.Exists(kIdentityFile));
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
  CHECK_TRUE(r.client.consent() == ConsentLevel::kNone);  // the saved None still applies
  CHECK_TRUE(r.client.AnonymousId().empty());
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.client.AnonymousId() != old_anon);
}

TEST(a_stuck_file_is_never_read_by_a_shutdown_flush_or_a_background_flush) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"old_event"});
  LockAllQueueFiles(r.files);
  r.client.EraseAndStop();
  r.client.OnBackground();
  r.client.Shutdown();
  r.Init(ConsentLevel::kNone);
  r.client.Flush();
  r.clock.AdvanceSeconds(60);
  r.client.Tick();
  CHECK_EQ(r.Posts(), std::size_t(0));
}

TEST(the_queue_count_does_not_include_the_files_the_marker_lists) {
  FakeFiles f;
  FakeClock clock;
  SeqIds ids;
  EventQueue q(f, clock, ids, 20, 100);
  for (int i = 0; i < 4; ++i) {
    q.Enqueue(Value::MakeObject());
    q.DrainToDisk();
    clock.Advance(std::chrono::milliseconds(5));
  }
  CHECK_EQ(q.DiskCount(), std::size_t(4));
  auto names = f.List(kQueueDir);
  std::sort(names.begin(), names.end());
  EraseMarker marker;
  marker.queue_files.insert(names[0]);
  marker.sent_files.insert(names[1]);
  CHECK_TRUE(EraseMarkerStore(f).Save(marker));
  CHECK_EQ(q.DiskCount(), std::size_t(2));
  const auto batch = q.ReadBatch(10);
  CHECK_EQ(batch.size(), std::size_t(2));
  CHECK_EQ(batch[0], names[2]);
  std::string json;
  CHECK_TRUE(!q.ReadEvent(names[0], &json));
  CHECK_TRUE(!q.ReadEvent(names[1], &json));
  CHECK_TRUE(q.ReadEvent(names[2], &json));
  marker.unknown = true;
  CHECK_TRUE(EraseMarkerStore(f).Save(marker));
  CHECK_EQ(q.DiskCount(), std::size_t(0));
  CHECK_EQ(q.ReadBatch(10).size(), std::size_t(0));
  CHECK_TRUE(!q.ReadEvent(names[2], &json));
}

TEST(the_disk_cap_counts_and_deletes_only_files_that_may_be_sent) {
  FakeFiles f;
  FakeClock clock;
  SeqIds ids;
  EventQueue q(f, clock, ids, 20, 2);
  for (int i = 0; i < 4; ++i) {
    q.Enqueue(Value::MakeObject());
    q.DrainToDisk();
    clock.Advance(std::chrono::milliseconds(5));
  }
  auto names = f.List(kQueueDir);
  std::sort(names.begin(), names.end());
  CHECK_EQ(names.size(), std::size_t(2));  // the cap held while nothing was listed
  EraseMarker marker;
  marker.queue_files.insert(names[0]);
  marker.sent_files.insert(names[1]);
  EraseMarkerStore(f).Save(marker);
  q.Enqueue(Value::MakeObject());
  q.DrainToDisk();
  CHECK_EQ(q.DiskCount(), std::size_t(1));
  CHECK_TRUE(f.Exists(QueuePath(names[0])));  // listed files are not the cap's to delete or count
  CHECK_TRUE(f.Exists(QueuePath(names[1])));
}

TEST(a_queue_folder_that_cannot_be_listed_is_unknown_and_everything_is_erased_at_the_next_start) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"old_event"});
  r.files.unreadable_dirs.insert(kQueueDir);
  r.client.EraseAndStop();
  CHECK_EQ(EraseErrors(r), 1);
  CHECK_TRUE(Contains(LastEraseMessage(r), "could not be listed"));
  CHECK_EQ(Marker(r.files), std::string("unknown\n"));
  CHECK_EQ(r.client.QueueSize(), std::size_t(0));
  r.client.Shutdown();
  r.files.unreadable_dirs.clear();
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(EraseErrors(r), 1);
  CHECK_TRUE(r.files.List(kQueueDir).empty());
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
}

// Identity

TEST(a_stuck_identity_file_is_ignored_and_new_ids_are_made_when_consent_is_raised) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  const std::string old_anon = r.client.AnonymousId();
  const std::string old_device = r.client.DeviceId();
  r.files.undeletable.insert(kIdentityFile);
  r.client.EraseAndStop();
  CHECK_EQ(EraseErrors(r), 1);
  CHECK_TRUE(Contains(LastEraseMessage(r), "the identity file"));
  CHECK_TRUE(r.files.Exists(kIdentityFile));
  CHECK_EQ(Marker(r.files), std::string("identity\n"));
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(!r.client.AnonymousId().empty() && r.client.AnonymousId() != old_anon);
  CHECK_TRUE(!r.client.DeviceId().empty() && r.client.DeviceId() != old_device);
  // The new ids went over the stuck file, so it holds nothing erased and the entry is gone.
  CHECK_TRUE(!Contains(r.files.files[kIdentityFile], old_anon));
  CHECK_TRUE(Contains(r.files.files[kIdentityFile], r.client.AnonymousId()));
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
}

TEST(when_the_new_ids_cannot_be_written_over_a_stuck_identity_file_they_live_in_memory_only) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  const std::string old_anon = r.client.AnonymousId();
  r.files.undeletable.insert(kIdentityFile);
  r.client.EraseAndStop();
  r.files.fail_write_if = [](const std::string& p) { return p == kIdentityFile; };
  r.client.SetConsent(ConsentLevel::kAnonymous);
  const std::string fresh = r.client.AnonymousId();
  CHECK_TRUE(!fresh.empty() && fresh != old_anon);
  CHECK_TRUE(Contains(r.files.files[kIdentityFile], old_anon));  // the stuck file still holds the old ids
  CHECK_TRUE(Contains(Marker(r.files), "identity\n"));  // so it stays listed
  r.client.Shutdown();
  r.files.undeletable.clear();
  r.Init(ConsentLevel::kAnonymous);  // the retry deletes it
  CHECK_TRUE(!r.files.Exists(kIdentityFile));
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
}

TEST(an_unknown_marker_makes_the_identity_store_ignore_the_file_and_keep_the_marker) {
  FakeFiles f;
  SeqIds ids;
  f.files[kIdentityFile] = R"({"anonymousId":"old-anon","deviceId":"old-device"})";
  f.files[kEraseMarkerFile] = "unknown\n";
  IdentityStore s(f, ids);
  CHECK_TRUE(s.Peek().empty());
  const std::string fresh = s.AnonymousId(ConsentLevel::kAnonymous);
  CHECK_TRUE(!fresh.empty() && fresh != "old-anon");
  CHECK_TRUE(!Contains(f.files[kIdentityFile], "old-anon"));
  CHECK_EQ(Marker(f), std::string("unknown\n"));  // only an identity entry is removed by a write
}

TEST(an_identity_entry_is_removed_once_the_new_ids_are_written) {
  FakeFiles f;
  SeqIds ids;
  f.files[kIdentityFile] = R"({"anonymousId":"old-anon","deviceId":"old-device"})";
  f.files[std::string(kIdentityFile) + ".tmp"] = R"({"anonymousId":"old-tmp","deviceId":"old-tmp-device"})";
  f.files[kEraseMarkerFile] = "identity\nqueue:a.json\n";
  IdentityStore s(f, ids);
  const std::string fresh = s.AnonymousId(ConsentLevel::kAnonymous);
  CHECK_TRUE(fresh != "old-anon" && fresh != "old-tmp");
  CHECK_EQ(Marker(f), std::string("queue:a.json\n"));
}

TEST(init_at_a_saved_none_deletes_the_identity_file_and_records_a_failure) {
  Rig r;
  r.files.files[kConsentFile] = "0";
  r.files.files[kIdentityFile] = R"({"anonymousId":"old-anon","deviceId":"old-device"})";
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(!r.files.Exists(kIdentityFile));
  CHECK_EQ(EraseErrors(r), 0);
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
  r.client.Shutdown();

  r.files.files[kIdentityFile] = R"({"anonymousId":"old-anon","deviceId":"old-device"})";
  r.files.undeletable.insert(kIdentityFile);
  r.Init(ConsentLevel::kFull);
  CHECK_EQ(EraseErrors(r), 1);
  CHECK_EQ(Marker(r.files), std::string("identity\n"));
  CHECK_TRUE(r.client.AnonymousId().empty());
  r.client.SetConsent(ConsentLevel::kAnonymous);  // the file is still locked: told again, and the old ids stay unused
  CHECK_EQ(EraseErrors(r), 2);
  CHECK_TRUE(!r.client.AnonymousId().empty() && r.client.AnonymousId() != "old-anon");
}

TEST(a_listed_identity_file_is_not_read_at_init_at_any_saved_consent) {
  Rig r;
  r.files.files[kConsentFile] = "1";
  r.files.files[kIdentityFile] = R"({"anonymousId":"old-anon","deviceId":"old-device"})";
  r.files.files[kEraseMarkerFile] = "identity\n";
  r.files.undeletable.insert(kIdentityFile);
  r.Init(ConsentLevel::kNone);  // the saved Anonymous wins over the default
  CHECK_TRUE(r.client.consent() == ConsentLevel::kAnonymous);
  CHECK_EQ(EraseErrors(r), 1);  // still locked: reported again
  CHECK_TRUE(!r.client.AnonymousId().empty() && r.client.AnonymousId() != "old-anon");
  CHECK_TRUE(!Contains(r.files.files[kIdentityFile], "old-anon"));
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
}

TEST(once_the_record_is_saved_the_in_memory_copy_is_dropped_and_the_new_ids_are_read_again) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.AnonymousId();
  r.files.undeletable.insert(kIdentityFile);
  r.files.fail_write_if = [](const std::string& p) { return Contains(p, "erase_pending"); };
  r.client.EraseAndStop();
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));  // the list lives in memory only
  r.files.fail_write_if = nullptr;
  r.client.SetConsent(ConsentLevel::kAnonymous);  // the list is saved now, and the new ids go over the old file
  const std::string fresh = r.client.AnonymousId();
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
  r.client.Shutdown();
  r.Init(ConsentLevel::kAnonymous);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(r.client.AnonymousId(), fresh);  // the file is read again, not ignored by a stale copy in memory
}

// The marker file

TEST(a_corrupt_empty_or_unreadable_marker_counts_as_unknown_and_everything_is_erased) {
  const std::vector<std::string> bad = {
      "",
      "\n \n",
      "garbage",
      "queue:../precious.json\n",
      "queue:a/b.json\n",
      "queue:a\\b.json\n",
      "queue:C:evil.json\n",
      "queue:noextension\n",
      "sent:/absolute.json\n",
      "sent:..\n",
      "identity\nnot an entry\n",
  };
  for (const std::string& text : bad) {
    Rig r;
    r.Init(ConsentLevel::kAnonymous);
    r.QueueOnDisk({"old_event"});
    const std::string old_anon = r.client.AnonymousId();
    r.client.Shutdown();
    r.files.files["imtbl_audience/precious.json"] = "keep";  // outside the queue folder: a bad name must not reach it
    r.files.files[kEraseMarkerFile] = text;
    r.Init(ConsentLevel::kAnonymous);
    CHECK_TRUE(r.files.List(kQueueDir).empty());
    CHECK_TRUE(!Contains(r.files.files[kIdentityFile], old_anon));
    CHECK_EQ(r.files.files["imtbl_audience/precious.json"], std::string("keep"));
    CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
    CHECK_EQ(EraseErrors(r), 0);
  }
  Rig r;  // a marker that cannot be read at all
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"old_event"});
  r.client.Shutdown();
  r.files.files[std::string(kEraseMarkerFile) + "/inside"] = "a folder where the file should be";
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(r.files.List(kQueueDir).empty());
}

TEST(the_marker_accepts_only_bare_event_file_names_and_round_trips) {
  FakeFiles f;
  EraseMarkerStore store(f);
  CHECK_TRUE(!store.Load().has_value());
  f.files[kEraseMarkerFile] = "identity\nqueue:1_a.json\nqueue:2_b.json.tmp\nsent:3_c.json\nsynced:4_d.json\n";
  auto m = store.Load();
  CHECK_TRUE(m.has_value() && m->identity && !m->unknown);
  CHECK_EQ(m->queue_files.size(), std::size_t(2));
  CHECK_EQ(m->sent_files.size(), std::size_t(1));
  CHECK_EQ(m->synced_files.size(), std::size_t(1));
  CHECK_TRUE(!m->HidesQueueFile("4_d.json"));  // a consent record name, not a queue file
  CHECK_TRUE(m->HidesQueueFile("3_c.json") && m->HidesQueueFile("1_a.json") && !m->HidesQueueFile("9_z.json"));
  CHECK_TRUE(store.Save(*m));
  CHECK_EQ(Marker(f), std::string("identity\nqueue:1_a.json\nqueue:2_b.json.tmp\nsent:3_c.json\nsynced:4_d.json\n"));
  CHECK_TRUE(store.Save(EraseMarker()));
  CHECK_TRUE(!f.Exists(kEraseMarkerFile));  // an empty list deletes the file
  f.files[kEraseMarkerFile] = "queue:../x.json\n";
  CHECK_TRUE(store.Load()->unknown);
  f.files[kEraseMarkerFile] = "queue:x.txt\n";
  CHECK_TRUE(store.Load()->unknown);
  f.files[kEraseMarkerFile] = "synced:../x.json\n";
  CHECK_TRUE(store.Load()->unknown);
  CHECK_TRUE(store.Load()->synced_files.empty());
  EraseMarker only_synced;
  only_synced.synced_files.insert("5_e.json");
  CHECK_TRUE(!only_synced.IsEmpty() && !only_synced.HasEraseEntries());  // listed, but no erase to report
  CHECK_TRUE(store.Save(only_synced));
  CHECK_EQ(Marker(f), std::string("synced:5_e.json\n"));
}

TEST(an_unfinished_marker_write_adds_its_whole_lines_and_never_marks_unknown) {
  FakeFiles f;
  EraseMarkerStore store(f);
  f.files[std::string(kEraseMarkerFile) + ".tmp"] = "identity\nqueue:a.json\nqueue:b.js";  // cut short
  auto m = store.Load();
  CHECK_TRUE(m.has_value() && m->identity && !m->unknown);
  CHECK_EQ(m->queue_files.size(), std::size_t(1));
  f.files[kEraseMarkerFile] = "queue:z.json\n";
  m = store.Load();
  CHECK_TRUE(m->identity && m->queue_files.count("z.json") == 1 && m->queue_files.count("a.json") == 1);
  CHECK_TRUE(store.Save(EraseMarker()));
  CHECK_TRUE(f.files.empty());  // both files go
}

TEST(erase_and_stop_writes_unknown_before_it_deletes_anything_so_a_crash_still_erases_everything) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"old_event"});
  r.client.AnonymousId();
  bool seen = false;
  std::string marker_at_first_delete = "<no delete>";
  std::map<std::string, std::string> disk_at_first_delete;
  r.files.before_remove = [&](const std::string& p) {
    if (seen || !r.files.files.count(p)) return;
    seen = true;
    marker_at_first_delete = Marker(r.files);
    disk_at_first_delete = r.files.files;
  };
  r.client.EraseAndStop();
  CHECK_EQ(marker_at_first_delete, std::string("unknown\n"));
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));  // nothing survived, so no marker is left

  // A process that died right after that first write: everything is still on disk and the marker says so.
  Rig crashed;
  crashed.files.files = disk_at_first_delete;
  CHECK_TRUE(!crashed.files.List(kQueueDir).empty());
  crashed.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(crashed.files.List(kQueueDir).empty());
  CHECK_TRUE(!crashed.files.Exists(kEraseMarkerFile));
  CHECK_EQ(EraseErrors(crashed), 0);
}

// Plain SetConsent(None)

TEST(plain_set_consent_none_keeps_earlier_events_and_records_only_a_failed_identity_delete) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.AnonymousId();
  r.QueueOnDisk({"early_event"});
  r.files.undeletable.insert(kIdentityFile);
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(EraseErrors(r), 1);
  CHECK_EQ(Marker(r.files), std::string("identity\n"));  // no queue entries: those events are still sent
  CHECK_TRUE(!r.files.List(kQueueDir).empty());
  CHECK_TRUE(Contains(r.SentLabels(), "early_event"));

  Rig clean;  // nothing stuck: no record, no error
  clean.Init(ConsentLevel::kAnonymous);
  clean.client.AnonymousId();
  clean.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(EraseErrors(clean), 0);
  CHECK_TRUE(!clean.files.Exists(kEraseMarkerFile));
}

TEST(a_plain_downgrade_to_none_merges_with_what_the_marker_already_lists) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.AnonymousId();
  r.files.files[kEraseMarkerFile] = "sent:1_a.json\n";
  r.files.files[QueuePath("1_a.json")] = "{}";
  r.files.undeletable.insert(kIdentityFile);
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(Marker(r.files), std::string("identity\nsent:1_a.json\n"));
  CHECK_EQ(EraseErrors(r), 1);
}

// Sent or dropped files

TEST(a_sent_file_that_cannot_be_deleted_is_not_sent_twice_and_raises_no_erase_error) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"first_event", "second_event"});
  const auto names = r.files.List(kQueueDir);
  const std::string stuck = *std::min_element(names.begin(), names.end());
  r.files.undeletable.insert(QueuePath(stuck));
  // A synchronous send that would repeat forever if the file were read again.
  int posts = 0;
  r.http.handler = [&posts](const HttpRequest& q) {
    if (q.method != "POST") return FakeHttp::Status(200, "{}");
    return ++posts > 5 ? FakeHttp::NetworkError("loop") : FakeHttp::Status(200, "{}");
  };
  int finished = 0;
  bool ok = false;
  r.client.Flush([&](const FlushResult& f) {
    ++finished;
    ok = f.ok;
  });
  CHECK_EQ(finished, 1);
  CHECK_TRUE(ok);
  CHECK_EQ(posts, 1);
  const std::string sent = Labels(SentMessages(r.http));
  CHECK_EQ(sent, std::string("session_start,game_launch,first_event,second_event"));
  CHECK_TRUE(r.files.Exists(QueuePath(stuck)));
  CHECK_EQ(Marker(r.files), "sent:" + stuck + "\n");
  CHECK_EQ(EraseErrors(r), 0);
  CHECK_EQ(WarningsAbout(r, "could not be deleted"), 1);
  CHECK_EQ(r.client.QueueSize(), std::size_t(0));
  r.clock.AdvanceSeconds(60);
  r.client.Tick();
  r.client.Flush();
  const std::string later = Labels(SentMessages(r.http));  // new events (a heartbeat) may go out, old ones never again
  CHECK_EQ(later, std::string("session_start,game_launch,first_event,second_event,session_heartbeat"));

  // Next launch, still locked: only a warning. Once unlocked it is deleted and the marker goes.
  r.client.Shutdown();
  r.warnings.clear();
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(EraseErrors(r), 0);
  CHECK_EQ(WarningsAbout(r, "cannot be deleted"), 1);
  CHECK_EQ(Marker(r.files), "sent:" + stuck + "\n");
  r.client.Shutdown();
  r.files.undeletable.clear();
  r.Init(ConsentLevel::kAnonymous);
  CHECK_TRUE(!r.files.Exists(QueuePath(stuck)));
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
}

TEST(a_queue_file_that_is_too_old_and_cannot_be_deleted_is_hidden_instead_of_skipped_every_time) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  const std::string old_name = "00000000000000000001_000000_00000000000040008000000000000099.json";
  r.files.files[QueuePath(old_name)] = "{}";
  r.files.undeletable.insert(QueuePath(old_name));
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(1));
  r.client.Flush();
  CHECK_EQ(r.client.QueueSize(), std::size_t(0));
  CHECK_EQ(Marker(r.files), "sent:" + old_name + "\n");
  CHECK_EQ(EraseErrors(r), 0);
}

TEST(a_logout_that_cannot_delete_a_queued_file_hides_it_and_only_warns) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"previous_player_event"});
  LockAllQueueFiles(r.files);
  r.client.Reset();
  CHECK_EQ(EraseErrors(r), 0);
  CHECK_EQ(WarningsAbout(r, "Logout"), 1);
  CHECK_TRUE(Contains(Marker(r.files), "sent:"));
  CHECK_TRUE(!Contains(Marker(r.files), "queue:"));
  CHECK_TRUE(!Contains(r.SentLabels(), "previous_player_event"));
}

// The record cannot be saved

TEST(when_the_record_cannot_be_saved_the_stuck_file_is_still_not_sent_this_run_and_a_later_save_clears_it) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"old_event"});
  LockAllQueueFiles(r.files);
  const std::size_t stuck = r.files.List(kQueueDir).size();
  r.files.fail_write_if = [](const std::string& p) { return Contains(p, "erase_pending"); };
  r.client.EraseAndStop();
  CHECK_EQ(EraseErrors(r), 1);
  CHECK_TRUE(Contains(LastEraseMessage(r), "a later launch cannot try again"));
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
  r.client.SetConsent(ConsentLevel::kAnonymous);  // the disk still refuses: told again, files still hidden
  CHECK_EQ(EraseErrors(r), 2);
  CHECK_TRUE(Contains(LastEraseMessage(r), "a later launch cannot try again"));
  r.client.Track("new_event");
  r.client.OnBackground();
  const std::string sent = r.SentLabels();
  CHECK_TRUE(Contains(sent, "new_event"));
  CHECK_TRUE(!Contains(sent, "old_event"));
  CHECK_EQ(r.files.List(kQueueDir).size(), stuck);

  // The disk works again: the next try saves the list, and the memory copy is no longer needed.
  r.files.fail_write_if = nullptr;
  r.client.SetConsent(ConsentLevel::kNone);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(EraseErrors(r), 3);
  CHECK_TRUE(!Contains(LastEraseMessage(r), "cannot try again"));
  CHECK_TRUE(Contains(Marker(r.files), "queue:"));
}

TEST(when_even_the_unknown_write_fails_nothing_is_sent_while_the_erase_runs) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"old_event"});
  r.files.fail_write_if = [](const std::string& p) { return Contains(p, "erase_pending"); };
  std::size_t posts_during_erase = 0;
  r.files.before_remove = [&](const std::string&) { posts_during_erase = r.Posts(); };
  r.client.EraseAndStop();
  CHECK_EQ(posts_during_erase, std::size_t(0));
  CHECK_EQ(EraseErrors(r), 0);  // everything was deleted, so there is nothing left to report
  CHECK_TRUE(r.files.List(kQueueDir).empty());
}

// The error reaches the game

TEST(each_erase_attempt_raises_the_error_once_and_a_clean_attempt_raises_none) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.AnonymousId();
  r.files.undeletable.insert(kIdentityFile);
  r.client.EraseAndStop();
  CHECK_EQ(EraseErrors(r), 1);
  r.client.EraseAndStop();
  CHECK_EQ(EraseErrors(r), 2);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_EQ(EraseErrors(r), 3);
  r.files.undeletable.clear();
  r.client.EraseAndStop();
  CHECK_EQ(EraseErrors(r), 3);
  CHECK_TRUE(!r.files.Exists(kIdentityFile));
}

TEST(erase_and_stop_called_again_from_its_own_error_still_saves_the_survivors_and_reports_once) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"old_event"});
  LockAllQueueFiles(r.files);
  r.files.fail_write_if = [](const std::string& p) { return p == kConsentFile || p == std::string(kConsentFile) + ".tmp"; };
  r.also_on_error = [&r](const AudienceError& e) {
    if (e.code == ErrorCode::kConsentPersistFailed) r.client.EraseAndStop();  // refused: one is already running
  };
  r.client.EraseAndStop();
  CHECK_EQ(EraseErrors(r), 1);
  CHECK_TRUE(Contains(Marker(r.files), "queue:"));
  CHECK_TRUE(!Contains(Marker(r.files), "unknown"));
}

// The consent change inside an erase reports a failed sync before the erase has saved its own list.
TEST(a_restart_and_a_second_erase_inside_the_first_ones_callback_loses_no_survivor_of_either) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"old_event"});
  LockAllQueueFiles(r.files);
  bool restarted = false;
  r.http.handler = [](const HttpRequest& q) {
    return q.method == "PUT" ? FakeHttp::NetworkError("offline") : FakeHttp::Status(200, "{}");
  };
  r.also_on_error = [&](const AudienceError& e) {
    if (e.code != ErrorCode::kConsentSyncFailed || restarted) return;
    restarted = true;
    r.client.Shutdown();
    r.Init(ConsentLevel::kFull);
    r.client.SetConsent(ConsentLevel::kAnonymous);
    r.client.AnonymousId();
    r.files.undeletable.insert(kIdentityFile);  // the second run's identity file gets locked too
    r.client.EraseAndStop();
  };
  r.client.EraseAndStop();
  CHECK_TRUE(restarted);
  const std::string marker = Marker(r.files);
  CHECK_TRUE(Contains(marker, "identity\n"));  // the second erase's survivor is still listed
  CHECK_TRUE(Contains(marker, "queue:"));      // and the first one's
  CHECK_TRUE(!Contains(marker, "unknown"));
}

TEST(a_file_that_can_be_neither_read_nor_deleted_does_not_make_a_flush_repeat_forever) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.QueueOnDisk({"first_event"});
  const auto names = r.files.List(kQueueDir);
  CHECK_TRUE(!names.empty());
  for (const auto& n : names) {
    r.files.unreadable.insert(QueuePath(n));
    r.files.undeletable.insert(QueuePath(n));
  }
  int finished = 0;
  r.client.Flush([&](const FlushResult&) { ++finished; });
  CHECK_EQ(finished, 1);
  CHECK_EQ(r.client.QueuedOnDisk(), std::size_t(0));
  CHECK_TRUE(Contains(Marker(r.files), "sent:"));
  CHECK_EQ(EraseErrors(r), 0);
  CHECK_EQ(r.Posts(), std::size_t(0));
}

TEST(an_error_callback_that_destroys_the_client_ends_the_reports_without_touching_it) {
  for (const bool through_erase : {true, false}) {
    FakeFiles files;
    FakeClock clock;
    SeqIds ids;
    FakeHttp http;
    auto client = std::make_unique<Client>(Client::Deps{clock, ids, files, http});
    std::vector<ErrorCode> codes;
    Config c;
    c.publishable_key = "pk_test";
    c.consent = ConsentLevel::kAnonymous;
    c.on_error = [&](const AudienceError& e) {
      codes.push_back(e.code);
      if (e.code == ErrorCode::kEraseFailed) client.reset();
    };
    CHECK_TRUE(client->Init(c).ok);
    client->AnonymousId();
    files.undeletable.insert(kIdentityFile);
    files.fail_write_if = [](const std::string& p) { return p == kConsentFile || p == std::string(kConsentFile) + ".tmp"; };
    if (through_erase) {
      client->EraseAndStop();
    } else {
      client->SetConsent(ConsentLevel::kNone);
    }
    CHECK_TRUE(client == nullptr);
    CHECK_EQ(codes.size(), std::size_t(1));  // the persist error is not raised into a destroyed client
    CHECK_TRUE(codes[0] == ErrorCode::kEraseFailed);
    CHECK_TRUE(Contains(Marker(files), "identity\n"));
  }
}

// Consent records the backend is done with, whose files cannot be deleted

namespace {

// The status of each consent PUT sent so far, in order, for example "anonymous,none".
std::string PutStatuses(const Rig& r) {
  std::string out;
  for (const HttpRequest& q : r.http.requests) {
    if (q.method != "PUT") continue;
    const std::string key = "\"status\":\"";
    const std::size_t at = q.body.find(key);
    if (at == std::string::npos) continue;
    const std::size_t from = at + key.size();
    out += (out.empty() ? "" : ",") + q.body.substr(from, q.body.find('"', from) - from);
  }
  return out;
}

// Locks the first how_many consent records the moment a delete of each is tried, until Unlock.
struct RecordLock {
  explicit RecordLock(Rig& rig, std::size_t how_many = 1000) : r(rig) {
    r.files.before_remove = [this, how_many](const std::string& p) {
      if (!locked || !Contains(p, kConsentSyncDir)) return;
      if (stuck.size() < how_many) stuck.insert(p);
      if (stuck.count(p)) r.files.undeletable.insert(p);
    };
  }
  void Unlock() {
    locked = false;
    r.files.undeletable.clear();
  }
  Rig& r;
  bool locked = true;
  std::set<std::string> stuck;
};

std::string OnlyConsentRecord(Rig& r) {
  const auto names = r.files.List(kConsentSyncDir);
  return names.size() == 1 ? names[0] : std::string("<not one record>");
}

int SyncErrors(const Rig& r) {
  return static_cast<int>(std::count_if(r.errors.begin(), r.errors.end(), [](const AudienceError& e) {
    return e.code == ErrorCode::kConsentSyncFailed;
  }));
}

}  // namespace

TEST(a_consent_record_with_a_stuck_file_does_not_hold_back_the_next_one) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  RecordLock lock(r, 1);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  const std::string first = OnlyConsentRecord(r);
  CHECK_EQ(Marker(r.files), "synced:" + first + "\n");
  CHECK_EQ(WarningsAbout(r, "could not be deleted from disk"), 1);
  r.clock.AdvanceSeconds(1);
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(PutStatuses(r), std::string("anonymous,none"));  // the opt-out went out at once, in order
  for (int i = 0; i < 3; ++i) {
    r.clock.AdvanceSeconds(10);
    r.client.Tick();
  }
  CHECK_EQ(PutStatuses(r), std::string("anonymous,none"));  // and the stuck one is not sent again
  CHECK_EQ(r.files.List(kConsentSyncDir).size(), std::size_t(1));  // only the stuck one is left
  CHECK_EQ(WarningsAbout(r, "could not be deleted from disk"), 1);
  CHECK_EQ(EraseErrors(r), 0);
}

TEST(after_a_restart_with_the_file_still_stuck_the_old_record_is_not_sent_again_and_newer_ones_are) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  RecordLock lock(r, 1);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  const std::string first = OnlyConsentRecord(r);
  r.http.handler = [](const HttpRequest& q) {
    return q.method == "PUT" ? FakeHttp::NetworkError("offline") : FakeHttp::Status(200, "{}");
  };
  r.clock.AdvanceSeconds(1);
  r.client.SetConsent(ConsentLevel::kNone);  // not delivered: it stays on disk for the next launch
  CHECK_EQ(r.files.List(kConsentSyncDir).size(), std::size_t(2));
  r.client.Shutdown();

  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200, "{}"); };
  r.http.requests.clear();
  r.warnings.clear();
  r.Init(ConsentLevel::kFull);  // the saved None wins
  CHECK_EQ(PutStatuses(r), std::string("none"));  // not the stale "anonymous" first
  CHECK_EQ(WarningsAbout(r, "could not be deleted from disk"), 1);
  CHECK_EQ(Marker(r.files), "synced:" + first + "\n");
  CHECK_EQ(r.files.List(kConsentSyncDir).size(), std::size_t(1));
  CHECK_EQ(EraseErrors(r), 0);
}

TEST(a_listed_consent_record_is_deleted_at_the_next_start_once_it_can_be_and_the_marker_goes) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  RecordLock lock(r, 1);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  const std::string first = OnlyConsentRecord(r);
  r.client.Shutdown();
  lock.Unlock();
  r.http.requests.clear();
  r.warnings.clear();
  r.Init(ConsentLevel::kFull);
  CHECK_TRUE(r.files.List(kConsentSyncDir).empty());
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
  CHECK_EQ(PutStatuses(r), std::string());
  CHECK_EQ(WarningsAbout(r, "could not be deleted from disk"), 0);
  CHECK_EQ(EraseErrors(r), 0);
  CHECK_TRUE(!r.files.Exists(std::string(kConsentSyncDir) + "/" + first));
}

TEST(a_listed_consent_record_is_deleted_when_consent_is_raised_too) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  RecordLock lock(r, 1);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(r.files.List(kConsentSyncDir).size(), std::size_t(1));
  lock.Unlock();
  r.client.SetConsent(ConsentLevel::kAnonymous);  // the retry runs before consent rises
  r.clock.AdvanceSeconds(1);
  r.client.Tick();
  CHECK_EQ(PutStatuses(r), std::string("anonymous,none,anonymous"));
  CHECK_TRUE(r.files.List(kConsentSyncDir).empty());
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
}

TEST(a_consent_record_rejected_for_good_with_a_stuck_file_behaves_the_same_and_raises_one_sync_error) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  RecordLock lock(r, 1);
  int puts = 0;
  r.http.handler = [&puts](const HttpRequest& q) {
    if (q.method == "PUT" && ++puts == 1) return FakeHttp::Status(400, "{}");
    return FakeHttp::Status(200, "{}");
  };
  r.client.SetConsent(ConsentLevel::kAnonymous);
  const std::string first = OnlyConsentRecord(r);
  CHECK_EQ(SyncErrors(r), 1);
  CHECK_EQ(Marker(r.files), "synced:" + first + "\n");
  r.clock.AdvanceSeconds(1);
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(PutStatuses(r), std::string("anonymous,none"));
  r.client.Shutdown();
  r.http.requests.clear();
  r.Init(ConsentLevel::kFull);
  CHECK_EQ(PutStatuses(r), std::string());  // not replayed
  CHECK_EQ(SyncErrors(r), 1);
  CHECK_EQ(EraseErrors(r), 0);
}

TEST(when_the_marker_cannot_be_saved_a_stuck_consent_record_holds_the_newer_ones_for_the_next_start) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  RecordLock lock(r, 1);
  r.files.fail_write_if = [](const std::string& p) { return Contains(p, "erase_pending"); };
  r.client.SetConsent(ConsentLevel::kAnonymous);
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
  CHECK_EQ(SyncErrors(r), 1);
  r.clock.AdvanceSeconds(1);
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(PutStatuses(r), std::string("anonymous"));  // the opt-out waits behind the held record
  for (int i = 0; i < 3; ++i) {
    r.clock.AdvanceSeconds(10);
    r.client.Tick();
  }
  CHECK_EQ(PutStatuses(r), std::string("anonymous"));
  CHECK_EQ(r.files.List(kConsentSyncDir).size(), std::size_t(2));
  CHECK_EQ(SyncErrors(r), 1);
  r.client.Shutdown();

  // A new process has no in-memory copy of the list, and the fault is gone.
  r.files.fail_write_if = nullptr;
  lock.Unlock();
  EraseMarkerStore(r.files).Save(EraseMarker());
  r.http.requests.clear();
  r.Init(ConsentLevel::kFull);  // the saved None wins
  CHECK_EQ(PutStatuses(r), std::string("anonymous,none"));  // oldest first, so the latest choice wins
  CHECK_TRUE(r.files.List(kConsentSyncDir).empty());
  CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
}

TEST(a_held_consent_record_is_released_in_the_same_run_once_its_list_can_be_saved) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  RecordLock lock(r, 1);
  r.files.fail_write_if = [](const std::string& p) { return Contains(p, "erase_pending"); };
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.clock.AdvanceSeconds(1);
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(PutStatuses(r), std::string("anonymous"));  // held
  r.clock.AdvanceSeconds(kHeldConsentRetrySeconds + 1);
  r.client.Tick();
  CHECK_EQ(PutStatuses(r), std::string("anonymous"));  // the list still cannot be saved: still held
  r.files.fail_write_if = nullptr;
  r.clock.AdvanceSeconds(kHeldConsentRetrySeconds + 1);
  r.client.Tick();
  CHECK_EQ(PutStatuses(r), std::string("anonymous,none"));  // released: the opt-out goes out
  CHECK_EQ(SyncErrors(r), 1);
  CHECK_EQ(r.files.List(kConsentSyncDir).size(), std::size_t(1));  // only the stuck one is left
  CHECK_TRUE(r.files.Exists(kEraseMarkerFile));  // and it is listed, so a restart never replays it
}

TEST(only_one_warning_per_run_however_many_consent_records_are_stuck) {
  Rig r;
  r.Init(ConsentLevel::kFull);
  RecordLock lock(r);
  r.client.SetConsent(ConsentLevel::kAnonymous);
  r.clock.AdvanceSeconds(1);
  r.client.SetConsent(ConsentLevel::kNone);
  CHECK_EQ(r.files.List(kConsentSyncDir).size(), std::size_t(2));
  CHECK_EQ(WarningsAbout(r, "could not be deleted from disk"), 1);
  r.client.Shutdown();
  r.warnings.clear();
  r.Init(ConsentLevel::kFull);  // both still stuck
  r.client.Tick();
  CHECK_EQ(WarningsAbout(r, "could not be deleted from disk"), 1);
  CHECK_EQ(PutStatuses(r), std::string("anonymous,none"));  // nothing replayed
}

TEST(a_marker_that_is_unknown_or_has_a_corrupt_synced_line_neither_hides_nor_deletes_consent_records) {
  const std::vector<std::string> texts = {"unknown\n", "synced:../x.json\n", "synced:a/b.json\n", "synced:noext\n",
                                          "synced:\n", "identity\nsynced:a\\b.json\n"};
  for (const std::string& text : texts) {
    Rig r;
    r.Init(ConsentLevel::kAnonymous);
    r.QueueOnDisk({"old_event"});
    r.client.Shutdown();
    r.http.requests.clear();
    const std::string record = std::string(kConsentSyncDir) + "/00001767323045000000_000100.json";
    r.files.files[record] = R"({"status":"none","source":"x","anonymousId":null})";
    r.files.files[kEraseMarkerFile] = text;
    r.Init(ConsentLevel::kAnonymous);
    CHECK_EQ(PutStatuses(r), std::string("none"));  // the pending opt-out is delivered
    CHECK_TRUE(r.files.List(kConsentSyncDir).empty());  // and deleted the normal way
    CHECK_TRUE(r.files.List(kQueueDir).empty());  // while the queue is erased, as an unknown marker means
    CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
    CHECK_EQ(EraseErrors(r), 0);
  }
}

TEST(a_marker_that_stays_unknown_does_not_hide_a_pending_consent_record) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.Shutdown();
  r.http.requests.clear();
  const std::string record = std::string(kConsentSyncDir) + "/00001767323045000000_000100.json";
  r.files.files[record] = R"({"status":"none","source":"x","anonymousId":null})";
  r.files.files[kEraseMarkerFile] = "unknown\n";
  r.files.unreadable_dirs.insert(kQueueDir);  // the erase cannot finish, so the marker stays unknown at the send
  r.Init(ConsentLevel::kAnonymous);
  CHECK_EQ(Marker(r.files), std::string("unknown\n"));
  CHECK_EQ(PutStatuses(r), std::string("none"));  // the opt-out is still delivered
  CHECK_TRUE(r.files.List(kConsentSyncDir).empty());
  CHECK_EQ(EraseErrors(r), 1);
}

TEST(a_warning_callback_that_shuts_down_while_a_consent_record_is_stuck_is_safe) {
  for (const bool rejected : {false, true}) {
    Rig r;
    r.also_on_warning = [&r](const std::string& w) {
      if (Contains(w, "could not be deleted from disk")) r.client.Shutdown();
    };
    r.Init(ConsentLevel::kFull);
    RecordLock lock(r);
    int puts = 0;
    r.http.handler = [&puts, rejected](const HttpRequest& q) {
      return FakeHttp::Status(q.method == "PUT" && rejected && ++puts == 1 ? 400 : 200, "{}");
    };
    r.client.SetConsent(ConsentLevel::kAnonymous);
    CHECK_TRUE(!r.client.initialized());
    CHECK_EQ(SyncErrors(r), 0);  // the client is shut down, so the rejection is not raised into it
    lock.Unlock();
    r.also_on_warning = nullptr;
    r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200, "{}"); };
    r.Init(ConsentLevel::kFull);  // the listed record is deleted, not sent again
    CHECK_EQ(PutStatuses(r), std::string("anonymous"));
    CHECK_TRUE(r.files.List(kConsentSyncDir).empty());
    CHECK_TRUE(!r.files.Exists(kEraseMarkerFile));
  }
}

TEST(erase_and_stop_keeps_consent_records_and_the_names_already_listed) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.AnonymousId();
  const std::string record = std::string(kConsentSyncDir) + "/00001767323045000000_000100.json";
  r.files.files[record] = R"({"status":"full","source":"x","anonymousId":null})";
  r.files.undeletable.insert(record);
  r.files.files[kEraseMarkerFile] = "synced:00001767323045000000_000100.json\n";
  r.client.EraseAndStop();
  CHECK_EQ(Marker(r.files), std::string("synced:00001767323045000000_000100.json\n"));  // kept, not wiped by unknown
  CHECK_TRUE(r.files.Exists(record));
  CHECK_EQ(PutStatuses(r), std::string("none"));  // the erase's own opt-out only, never the stale level
  CHECK_EQ(EraseErrors(r), 0);
}

TEST(a_consent_record_listed_while_an_erase_runs_is_kept_in_the_final_marker) {
  Rig r;
  r.Init(ConsentLevel::kAnonymous);
  r.client.AnonymousId();
  RecordLock lock(r);
  r.client.EraseAndStop();  // its own opt-out is sent during the erase and its file is stuck
  CHECK_EQ(PutStatuses(r), std::string("none"));
  CHECK_EQ(r.files.List(kConsentSyncDir).size(), std::size_t(1));
  CHECK_EQ(Marker(r.files), "synced:" + r.files.List(kConsentSyncDir)[0] + "\n");
  CHECK_EQ(EraseErrors(r), 0);
}

TEST(a_stale_consent_record_that_cannot_be_deleted_is_never_sent_and_goes_once_unlocked) {
  Rig r;
  const std::string stale = std::string(kConsentSyncDir) + "/00000000000000000001_000000.json";
  r.files.files[stale] = R"({"status":"full","source":"x","anonymousId":null})";  // 1970
  r.files.undeletable.insert(stale);
  r.Init(ConsentLevel::kNone);
  r.client.Tick();
  CHECK_EQ(PutStatuses(r), std::string());
  CHECK_TRUE(r.files.Exists(stale));
  r.client.Shutdown();
  r.files.undeletable.clear();
  r.Init(ConsentLevel::kNone);
  CHECK_EQ(PutStatuses(r), std::string());
  CHECK_TRUE(!r.files.Exists(stale));
}

TEST(the_disk_cap_hides_an_oldest_file_it_cannot_delete_instead_of_leaving_it_to_be_sent) {
  FakeFiles f;
  FakeClock clock;
  SeqIds ids;
  EventQueue q(f, clock, ids, 20, 2);
  for (int i = 0; i < 2; ++i) {
    q.Enqueue(Value::MakeObject());
    q.DrainToDisk();
    clock.Advance(std::chrono::milliseconds(5));
  }
  auto names = f.List(kQueueDir);
  std::sort(names.begin(), names.end());
  f.undeletable.insert(QueuePath(names[0]));
  q.Enqueue(Value::MakeObject());
  q.DrainToDisk();  // over the cap: the oldest should go
  CHECK_TRUE(f.Exists(QueuePath(names[0])));
  CHECK_EQ(q.DiskCount(), std::size_t(2));
  CHECK_EQ(q.TakeStuckCount(), std::size_t(1));
  const auto batch = q.ReadBatch(10);
  CHECK_EQ(batch.size(), std::size_t(2));
  CHECK_TRUE(std::find(batch.begin(), batch.end(), names[0]) == batch.end());
  CHECK_EQ(Marker(f), "sent:" + names[0] + "\n");
}
