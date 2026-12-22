#pragma once

// The files a delete could not remove, saved so they are never sent or reused and are deleted again later.
#include <optional>
#include <set>
#include <string>

#include "ImmutableAudienceCore/Ports.h"

namespace imtbl::audience {

inline constexpr const char* kEraseMarkerFile = "imtbl_audience/erase_pending";

// The files the platform layer caches for the advertising ID and the install referrer, and the unfinished write of each
// (which can hold the ID after a kill). Bare names: the platform layer decides where they live.
inline const std::set<std::string>& AdIdFileNames() {
  static const std::set<std::string> names = {"gaid", "gaid.tmp", "install_referrer", "install_referrer.tmp"};
  return names;
}

// The file holds one entry per line: "identity", "queue:<file name>", "sent:<file name>", "synced:<file name>",
// "adid:<file name>" or "unknown".
//   identity  the identity file could not be deleted. It is ignored and overwritten with new ids.
//   queue:    an event file an erase could not delete.
//   sent:     an event file that was sent or dropped and could not be deleted afterwards. No erase was asked for, so it
//             is never reported as an erase failure.
//   synced:   a consent record the backend is done with that could not be deleted. It is never sent again, so a restart
//             does not replay an old level over a newer one. Only these names are skipped: unknown never hides or
//             deletes consent records, because one may be an opt-out that has not been delivered.
//   adid:     a cached advertising ID or install referrer file (Android) that a delete could not remove. Only the four
//             names in AdIdFileNames are accepted. A listed file is never read.
//   unknown   the list cannot be trusted (unreadable, corrupt, or a folder that could not be listed), so any file may be
//             a survivor and everything in the queue, and every ad ID cache file, is deleted again at the next chance.
struct EraseMarker {
  bool identity = false;
  bool unknown = false;
  std::set<std::string> queue_files;
  std::set<std::string> sent_files;
  std::set<std::string> synced_files;
  std::set<std::string> adid_files;

  // Something an erase left behind. sent_files and synced_files do not count.
  bool HasEraseEntries() const { return identity || unknown || !queue_files.empty() || !adid_files.empty(); }
  bool IsEmpty() const { return !HasEraseEntries() && sent_files.empty() && synced_files.empty(); }
  // True for a queue file that must not be read or sent.
  bool HidesQueueFile(const std::string& name) const {
    return unknown || queue_files.count(name) != 0 || sent_files.count(name) != 0;
  }
  // True for an ad ID cache file that must not be read.
  bool HidesAdIdFile(const std::string& name) const { return unknown || adid_files.count(name) != 0; }
  void MergeFrom(const EraseMarker& other);
  // For an error message, for example "the identity file and queued event files". Sent files are left out.
  std::string Describe() const;
};

// Reads and writes the marker file under the data folder. Every store that reads the queue folder or the identity file
// builds one over the same IFileStore, so they all see the same list.
class EraseMarkerStore {
 public:
  explicit EraseMarkerStore(IFileStore& files) : files_(files) {}

  // Empty when there is no marker and no list waiting to be saved. An unreadable or corrupt marker counts as unknown.
  std::optional<EraseMarker> Load();
  // Writes the marker, or deletes it when nothing is left. False when the disk refused. A list that could not be
  // saved is kept in memory for this data folder, and Load merges it, until a save works.
  bool Save(const EraseMarker& marker);
  // Adds entries to what is already listed.
  bool Add(const EraseMarker& additions);
  // The identity file was overwritten with new ids, so it no longer holds erased ones.
  void ClearIdentity();

 private:
  bool ReadInto(const std::string& path, bool whole_file, EraseMarker* out);
  bool Write(const EraseMarker& marker);

  IFileStore& files_;
};

}  // namespace imtbl::audience
