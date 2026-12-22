#pragma once

// Small persisted state under imtbl_audience/: consent level, anonymous and device ids, last-seen game version.
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "ImmutableAudienceCore/EraseMarker.h"
#include "ImmutableAudienceCore/Ports.h"
#include "ImmutableAudienceCore/Types.h"

namespace imtbl::audience {

inline constexpr const char* kRootDir = "imtbl_audience";
inline constexpr const char* kConsentFile = "imtbl_audience/consent";
inline constexpr const char* kIdentityFile = "imtbl_audience/identity";
inline constexpr const char* kAppVersionFile = "imtbl_audience/app_version";
inline constexpr const char* kQueueDir = "imtbl_audience/queue";
inline constexpr const char* kConsentSyncDir = "imtbl_audience/consent_sync";

class ConsentStore {
 public:
  explicit ConsentStore(IFileStore& files) : files_(files) {}
  bool Save(ConsentLevel level);
  // Overwrites the main file without a temp file, for when Save cannot make one. False if there is no main file.
  bool TryOverwrite(ConsentLevel level);
  // Deletes the saved level and any unfinished write of it, so the next launch uses the config default.
  void Clear();
  // Deletes only the unfinished write, so the main file is read again.
  void RemoveUnfinishedWrite();
  // Empty on missing, malformed or unreadable file. A whole .tmp (a replace that did not finish) beats the main file.
  std::optional<ConsentLevel> Load();

 private:
  IFileStore& files_;
};

// Consent PUTs the backend has not acknowledged yet, one file each, so an offline opt-out still arrives after a restart.
// A file is exactly the PUT body. Erasing local data keeps them: the backend still has to be told. Files older than
// kStaleEventDays and unfinished writes (.tmp) are dropped. A record the backend is done with whose file cannot be
// deleted is listed in the erase marker as synced, and Load skips it.
class ConsentSyncStore {
 public:
  struct Pending {
    std::string name, body;
  };
  ConsentSyncStore(IFileStore& files, IClock& clock) : files_(files), clock_(clock), markers_(files) {}
  // Returns the file name, empty if the write failed (the sync then lives in memory only).
  std::string Add(const std::string& body);
  // Oldest first. Malformed and stale files are deleted. Records listed as synced are skipped.
  std::vector<Pending> Load();
  // For a record the backend is done with. True when the file is gone (an empty name has none). A file that could not
  // be deleted is listed in the marker, so it is never sent again, and false is returned. recorded says whether that
  // listing was saved to disk.
  bool Retire(const std::string& name, bool* recorded);
  // Deletes the listed records again. Those still there go in survivors.
  void DeleteNamed(const std::set<std::string>& names, std::set<std::string>* survivors);

 private:
  bool Remove(const std::string& name);

  IFileStore& files_;
  IClock& clock_;
  unsigned long long seq_ = 0;
  EraseMarkerStore markers_;
};

// Anonymous id + device id. The device id survives RotateAnonymous (logout) and both are
// wiped by Reset (opt-out). On a failed write the ids still live in memory for this run, and a whole .tmp beats the
// main file at the next launch. While the erase marker lists the identity file, or is unknown, the file is ignored: new
// ids are made and written over it.
class IdentityStore {
 public:
  IdentityStore(IFileStore& files, IIdGenerator& ids) : files_(files), ids_(ids), erase_(files) {}

  // Existing anonymous id without creating one. Empty if none.
  std::string Peek();
  // Empty when consent is None.
  std::string AnonymousId(ConsentLevel consent);
  std::string DeviceId(ConsentLevel consent);
  void RotateAnonymous();
  // False when the identity file or its unfinished write is still on disk afterwards.
  bool Reset();
  void ClearCache();

 private:
  bool ReadFile(std::string* content);
  bool ErasePending();
  bool RemoveFile();
  void LoadOrGenerate();
  void Persist();

  IFileStore& files_;
  IIdGenerator& ids_;
  std::string anon_, device_;
  EraseMarkerStore erase_;
};

enum class LaunchKind { kNone, kFirstLaunch, kUpdated };

// Compares the running game version with the one saved on the previous launch.
class VersionTracker {
 public:
  explicit VersionTracker(IFileStore& files) : files_(files) {}
  // Saves current_version; an existing player seen for the first time is recorded silently.
  LaunchKind Observe(const std::string& current_version, bool had_prior_state, std::string* previous_version);

 private:
  IFileStore& files_;
};

}  // namespace imtbl::audience
