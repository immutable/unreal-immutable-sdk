#include "ImmutableAudienceCore/EventQueue.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "ImmutableAudienceCore/Constants.h"
#include "ImmutableAudienceCore/Stores.h"

namespace imtbl::audience {
namespace {

bool IsEventFile(const std::string& n) { return n.size() > 5 && n.compare(n.size() - 5, 5, ".json") == 0; }

bool IsTmpFile(const std::string& n) { return n.size() > 4 && n.compare(n.size() - 4, 4, ".tmp") == 0; }

std::string Path(const std::string& name) { return std::string(kQueueDir) + "/" + name; }

}  // namespace

void EventQueue::DrainToDisk() {
  if (memory_.empty()) return;
  if (disk_count_ < 0) disk_count_ = static_cast<long long>(DiskCount());
  while (!memory_.empty()) {
    const Value msg = std::move(memory_.front());
    memory_.pop_front();
    using namespace std::chrono;
    const long long micros = duration_cast<microseconds>(clock_.NowUtc().time_since_epoch()).count();
    // micros, then a per-run counter (events within one microsecond keep their order),
    // then a uuid (events from different runs never collide).
    char prefix[48];
    std::snprintf(prefix, sizeof prefix, "%020lld_%06llu_", micros < 0 ? 0 : micros, seq_++);
    std::string id = ids_.NewId();
    id.erase(std::remove(id.begin(), id.end(), '-'), id.end());
    if (files_.WriteAtomic(Path(std::string(prefix) + id + ".json"), msg.ToJson())) ++disk_count_;
  }
  if (disk_count_ > static_cast<long long>(max_disk_events_)) {
    std::vector<std::string> names = SendableNames();
    std::sort(names.begin(), names.end());  // names start with a zero-padded timestamp: oldest first
    if (names.size() > max_disk_events_) {
      names.resize(names.size() - max_disk_events_);
      Delete(names);  // dropped, and one that cannot be deleted is hidden instead of sent later
    }
    disk_count_ = static_cast<long long>(DiskCount());
  }
}

bool EventQueue::PurgeAll(EraseMarker* survivors) {
  memory_.clear();
  disk_count_ = -1;
  std::vector<std::string> names;
  if (!files_.List(kQueueDir, &names)) {
    if (survivors) survivors->unknown = true;
    return false;
  }
  bool all_gone = true;
  for (const auto& n : names) {
    if (!(IsEventFile(n) || IsTmpFile(n)) || files_.Remove(Path(n))) continue;  // .tmp: a write that did not finish
    all_gone = false;
    if (survivors) survivors->queue_files.insert(n);
  }
  return all_gone;
}

void EventQueue::DeleteNamed(const std::set<std::string>& names, std::set<std::string>* survivors) {
  disk_count_ = -1;
  for (const auto& n : names) {
    if (!files_.Remove(Path(n))) survivors->insert(n);
  }
}

std::vector<std::string> EventQueue::SendableNames() {
  std::vector<std::string> out;
  std::vector<std::string> listed;
  if (!files_.List(kQueueDir, &listed)) return out;
  const std::optional<EraseMarker> hidden = markers_.Load();
  for (auto& n : listed) {
    if (IsEventFile(n) && !(hidden && hidden->HidesQueueFile(n))) out.push_back(std::move(n));
  }
  return out;
}

void EventQueue::HideFinished(const std::set<std::string>& names) {
  if (names.empty()) return;
  stuck_count_ += names.size();
  EraseMarker stuck;
  stuck.sent_files = names;
  markers_.Add(stuck);
}

std::vector<std::string> EventQueue::ReadBatch(std::size_t max_count) {
  std::vector<std::string> out;
  if (max_count == 0) return out;
  max_count = std::min<std::size_t>(max_count, kMaxBatchSize);

  using namespace std::chrono;
  const long long now = duration_cast<microseconds>(clock_.NowUtc().time_since_epoch()).count();
  const long long past = now - duration_cast<microseconds>(hours(24 * kStaleEventDays)).count();
  const long long future = now + duration_cast<microseconds>(hours(24)).count();

  std::vector<std::string> names = SendableNames();
  std::sort(names.begin(), names.end());

  std::set<std::string> stuck;
  for (const auto& n : names) {
    if (out.size() >= max_count) break;
    const std::size_t us = n.find('_');
    if (us != std::string::npos && us > 0) {
      const long long ts = std::strtoll(n.substr(0, us).c_str(), nullptr, 10);
      if (ts < past || ts > future) {
        if (!files_.Remove(Path(n))) stuck.insert(n);
        disk_count_ = -1;
        continue;
      }
    }
    out.push_back(n);
  }
  HideFinished(stuck);
  return out;
}

bool EventQueue::ReadEvent(const std::string& name, std::string* json) {
  const std::optional<EraseMarker> hidden = markers_.Load();
  if (hidden && hidden->HidesQueueFile(name)) return false;
  return files_.ReadAll(Path(name), json);
}

void EventQueue::Delete(const std::vector<std::string>& names) {
  disk_count_ = -1;
  std::set<std::string> stuck;
  for (const auto& n : names) {
    if (!files_.Remove(Path(n))) stuck.insert(n);
  }
  HideFinished(stuck);
}

std::size_t EventQueue::DiskCount() { return SendableNames().size(); }

std::size_t EventQueue::TakeStuckCount() {
  const std::size_t n = stuck_count_;
  stuck_count_ = 0;
  return n;
}

}  // namespace imtbl::audience
