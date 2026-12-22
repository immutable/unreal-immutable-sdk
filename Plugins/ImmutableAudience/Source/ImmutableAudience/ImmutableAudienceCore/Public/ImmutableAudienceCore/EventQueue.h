#pragma once

// Two-stage queue: an in-memory buffer drained to one file per event under
// imtbl_audience/queue/, oldest first. A crash loses at most the in-memory buffer.
// Files the erase marker lists (see EraseMarker) are never read, sent or counted.
#include <deque>
#include <set>
#include <string>
#include <vector>

#include "ImmutableAudienceCore/Constants.h"
#include "ImmutableAudienceCore/EraseMarker.h"
#include "ImmutableAudienceCore/Ports.h"
#include "ImmutableAudienceCore/Value.h"

namespace imtbl::audience {

class EventQueue {
 public:
  EventQueue(IFileStore& files, IClock& clock, IIdGenerator& ids, int events_before_disk_save,
             std::size_t max_disk_events = kDefaultMaxQueuedEvents)
      : files_(files),
        clock_(clock),
        ids_(ids),
        events_before_disk_save_(events_before_disk_save < 1 ? 1 : events_before_disk_save),
        max_disk_events_(max_disk_events < 1 ? 1 : max_disk_events),
        markers_(files) {}

  void Enqueue(Value message) { memory_.push_back(std::move(message)); }
  std::size_t InMemoryCount() const { return memory_.size(); }
  bool ShouldDrain() const { return memory_.size() >= static_cast<std::size_t>(events_before_disk_save_); }

  // Writes every buffered event to disk. A failed write drops that event (best effort).
  // The disk queue is capped: past max_disk_events the oldest files are deleted.
  void DrainToDisk();
  // Discards every pending event, in memory and on disk (logout, erase). True when no file is left. A file that could
  // not be deleted goes in survivors->queue_files, and a folder that could not be listed sets survivors->unknown.
  bool PurgeAll(EraseMarker* survivors = nullptr);
  // Deletes the files a marker named, by name. A file that is still there goes in survivors.
  void DeleteNamed(const std::set<std::string>& names, std::set<std::string>* survivors);

  // Up to max_count queue file names (relative to the queue dir), oldest first. Files
  // whose timestamp is more than 30 days old or 24 h ahead are deleted and skipped.
  std::vector<std::string> ReadBatch(std::size_t max_count);
  bool ReadEvent(const std::string& name, std::string* json);
  // For files that were sent or dropped. One that cannot be deleted is listed in the marker as sent, or it would be
  // read and sent again.
  void Delete(const std::vector<std::string>& names);
  std::size_t DiskCount();
  // How many sent or dropped files could not be deleted since the last call, for one warning.
  std::size_t TakeStuckCount();

 private:
  IFileStore& files_;
  IClock& clock_;
  IIdGenerator& ids_;
  int events_before_disk_save_;
  std::deque<Value> memory_;
  std::size_t max_disk_events_;
  long long disk_count_ = -1;  // -1 = unknown, recounted lazily
  unsigned long long seq_ = 0;
  std::size_t stuck_count_ = 0;
  EraseMarkerStore markers_;

  // Event files that may be sent: not listed in the marker, and none at all while the marker is unknown.
  std::vector<std::string> SendableNames();
  void HideFinished(const std::set<std::string>& names);
};

}  // namespace imtbl::audience
