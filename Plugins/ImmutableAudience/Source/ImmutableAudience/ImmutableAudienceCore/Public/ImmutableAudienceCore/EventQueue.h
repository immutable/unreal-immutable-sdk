#pragma once

// Two-stage queue: an in-memory buffer drained to one file per event under
// imtbl_audience/queue/, oldest first. A crash loses at most the in-memory buffer.
#include <deque>
#include <string>
#include <vector>

#include "ImmutableAudienceCore/Constants.h"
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
        max_disk_events_(max_disk_events < 1 ? 1 : max_disk_events) {}

  void Enqueue(Value message) { memory_.push_back(std::move(message)); }
  std::size_t InMemoryCount() const { return memory_.size(); }
  bool ShouldDrain() const { return memory_.size() >= static_cast<std::size_t>(events_before_disk_save_); }

  // Writes every buffered event to disk. A failed write drops that event (best effort).
  // The disk queue is capped: past max_disk_events the oldest files are deleted.
  void DrainToDisk();
  // Discards every pending event, in memory and on disk (logout).
  void PurgeAll();

  // Up to max_count queue file names (relative to the queue dir), oldest first. Files
  // whose timestamp is more than 30 days old or 24 h ahead are deleted and skipped.
  std::vector<std::string> ReadBatch(std::size_t max_count);
  bool ReadEvent(const std::string& name, std::string* json);
  void Delete(const std::vector<std::string>& names);
  std::size_t DiskCount();

 private:
  IFileStore& files_;
  IClock& clock_;
  IIdGenerator& ids_;
  int events_before_disk_save_;
  std::deque<Value> memory_;
  std::size_t max_disk_events_;
  long long disk_count_ = -1;  // -1 = unknown, recounted lazily
  unsigned long long seq_ = 0;
};

}  // namespace imtbl::audience
