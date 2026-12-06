#include "ImmutableAudienceCore/EventQueue.h"

#include <algorithm>
#include <cstdio>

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
    std::vector<std::string> names;
    for (auto& n : files_.List(kQueueDir)) {
      if (IsEventFile(n)) names.push_back(std::move(n));
    }
    std::sort(names.begin(), names.end());  // names start with a zero-padded timestamp: oldest first
    for (std::size_t i = 0; i + max_disk_events_ < names.size(); ++i) files_.Remove(Path(names[i]));
    disk_count_ = static_cast<long long>(DiskCount());
  }
}

void EventQueue::PurgeAll() {
  memory_.clear();
  disk_count_ = -1;
  for (const auto& n : files_.List(kQueueDir)) {
    if (IsEventFile(n) || IsTmpFile(n)) files_.Remove(Path(n));  // .tmp: a write that did not finish
  }
}

std::vector<std::string> EventQueue::ReadBatch(std::size_t max_count) {
  std::vector<std::string> out;
  if (max_count == 0) return out;
  max_count = std::min<std::size_t>(max_count, kMaxBatchSize);

  using namespace std::chrono;
  const long long now = duration_cast<microseconds>(clock_.NowUtc().time_since_epoch()).count();
  const long long past = now - duration_cast<microseconds>(hours(24 * kStaleEventDays)).count();
  const long long future = now + duration_cast<microseconds>(hours(24)).count();

  std::vector<std::string> names;
  for (auto& n : files_.List(kQueueDir)) {
    if (IsEventFile(n)) names.push_back(std::move(n));
  }
  std::sort(names.begin(), names.end());

  for (const auto& n : names) {
    if (out.size() >= max_count) break;
    const std::size_t us = n.find('_');
    if (us != std::string::npos && us > 0) {
      const long long ts = std::strtoll(n.substr(0, us).c_str(), nullptr, 10);
      if (ts < past || ts > future) {
        files_.Remove(Path(n));
        disk_count_ = -1;
        continue;
      }
    }
    out.push_back(n);
  }
  return out;
}

bool EventQueue::ReadEvent(const std::string& name, std::string* json) { return files_.ReadAll(Path(name), json); }

void EventQueue::Delete(const std::vector<std::string>& names) {
  disk_count_ = -1;
  for (const auto& n : names) files_.Remove(Path(n));
}

std::size_t EventQueue::DiskCount() {
  std::size_t c = 0;
  for (const auto& n : files_.List(kQueueDir)) c += IsEventFile(n) ? 1 : 0;
  return c;
}

}  // namespace imtbl::audience
