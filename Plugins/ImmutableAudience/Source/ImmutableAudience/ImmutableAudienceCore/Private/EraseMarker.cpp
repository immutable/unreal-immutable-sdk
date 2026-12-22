#include "ImmutableAudienceCore/EraseMarker.h"

#include <map>
#include <vector>

#include "Strings.h"

namespace imtbl::audience {
namespace {

constexpr const char* kIdentityLine = "identity";
constexpr const char* kUnknownLine = "unknown";
constexpr const char* kQueuePrefix = "queue:";
constexpr const char* kSentPrefix = "sent:";
constexpr const char* kSyncedPrefix = "synced:";
constexpr const char* kAdIdPrefix = "adid:";

// The list as it should be when the last save failed, per data folder. Without it a folder that cannot be written
// would let this run send or read the files the list was meant to hide.
std::map<std::string, EraseMarker>& Unsaved() {
  static std::map<std::string, EraseMarker> unsaved;
  return unsaved;
}

bool StartsWith(const std::string& s, const std::string& prefix) { return s.compare(0, prefix.size(), prefix) == 0; }

bool EndsWith(const std::string& s, const std::string& suffix) {
  return s.size() > suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// The names become paths, so only a bare name of one of our own queue or consent record files is accepted.
bool IsFileName(const std::string& name) {
  for (const char ch : name) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
        c == '|') {
      return false;
    }
  }
  return EndsWith(name, ".json") || EndsWith(name, ".tmp");
}

// False for a line that is not an entry.
bool AddLine(const std::string& line, EraseMarker* into) {
  if (line == kIdentityLine) {
    into->identity = true;
    return true;
  }
  if (line == kUnknownLine) {
    into->unknown = true;
    return true;
  }
  if (StartsWith(line, kAdIdPrefix)) {
    const std::string name = line.substr(std::string(kAdIdPrefix).size());
    if (AdIdFileNames().count(name) == 0) return false;  // the name becomes a path, so only our own four are accepted
    into->adid_files.insert(name);
    return true;
  }
  const bool queue = StartsWith(line, kQueuePrefix);
  const bool sent = StartsWith(line, kSentPrefix);
  if (!queue && !sent && !StartsWith(line, kSyncedPrefix)) return false;
  const std::string name = line.substr(std::string(queue ? kQueuePrefix : sent ? kSentPrefix : kSyncedPrefix).size());
  if (!IsFileName(name)) return false;
  (queue ? into->queue_files : sent ? into->sent_files : into->synced_files).insert(name);
  return true;
}

std::string Join(const std::vector<std::string>& parts) {
  std::string out;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    out += i == 0 ? "" : (i + 1 == parts.size() ? " and " : ", ");
    out += parts[i];
  }
  return out;
}

}  // namespace

void EraseMarker::MergeFrom(const EraseMarker& other) {
  identity = identity || other.identity;
  unknown = unknown || other.unknown;
  queue_files.insert(other.queue_files.begin(), other.queue_files.end());
  sent_files.insert(other.sent_files.begin(), other.sent_files.end());
  synced_files.insert(other.synced_files.begin(), other.synced_files.end());
  adid_files.insert(other.adid_files.begin(), other.adid_files.end());
}

std::string EraseMarker::Describe() const {
  std::vector<std::string> parts;
  if (identity) parts.push_back("the identity file");
  if (!queue_files.empty()) parts.push_back("queued event files");
  if (!adid_files.empty()) parts.push_back("cached advertising ID files");
  if (unknown) parts.push_back("files in a folder that could not be listed");
  return Join(parts);
}

// whole_file: the marker itself. A line that is not an entry, or no entry at all, makes it unknown. Otherwise this is
// the .tmp of a write that did not finish, and only its complete lines count: more entries are never a loss.
bool EraseMarkerStore::ReadInto(const std::string& path, bool whole_file, EraseMarker* out) {
  if (!files_.Exists(path)) return false;
  std::string text;
  if (!files_.ReadAll(path, &text)) {
    if (whole_file) out->unknown = true;
    return whole_file;
  }
  std::size_t entries = 0;
  bool bad = false;
  std::size_t start = 0;
  while (start < text.size()) {
    const std::size_t end = text.find('\n', start);
    if (end == std::string::npos && !whole_file) break;
    const std::string line = Trim(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
    start = end == std::string::npos ? text.size() : end + 1;
    if (line.empty()) continue;
    if (AddLine(line, out)) {
      ++entries;
    } else {
      bad = true;
    }
  }
  if (whole_file && (bad || entries == 0)) out->unknown = true;
  return whole_file || entries > 0;
}

std::optional<EraseMarker> EraseMarkerStore::Load() {
  EraseMarker marker;
  bool found = ReadInto(kEraseMarkerFile, true, &marker);
  found = ReadInto(std::string(kEraseMarkerFile) + ".tmp", false, &marker) || found;
  const auto unsaved = Unsaved().find(files_.Location());
  if (unsaved != Unsaved().end()) {
    marker.MergeFrom(unsaved->second);
    found = true;
  }
  if (!found) return std::nullopt;
  return marker;
}

bool EraseMarkerStore::Write(const EraseMarker& marker) {
  const std::string tmp = std::string(kEraseMarkerFile) + ".tmp";
  if (marker.IsEmpty()) {
    const bool main_gone = files_.Remove(kEraseMarkerFile);
    const bool tmp_gone = files_.Remove(tmp);
    return main_gone && tmp_gone;
  }
  std::string text;
  if (marker.identity) text += std::string(kIdentityLine) + "\n";
  if (marker.unknown) text += std::string(kUnknownLine) + "\n";
  for (const auto& name : marker.queue_files) text += kQueuePrefix + name + "\n";
  for (const auto& name : marker.sent_files) text += kSentPrefix + name + "\n";
  for (const auto& name : marker.synced_files) text += kSyncedPrefix + name + "\n";
  for (const auto& name : marker.adid_files) text += kAdIdPrefix + name + "\n";
  return files_.WriteAtomic(kEraseMarkerFile, text);
}

bool EraseMarkerStore::Save(const EraseMarker& marker) {
  const bool saved = Write(marker);
  if (saved || marker.IsEmpty()) {
    Unsaved().erase(files_.Location());
  } else {
    Unsaved()[files_.Location()] = marker;
  }
  return saved;
}

bool EraseMarkerStore::Add(const EraseMarker& additions) {
  EraseMarker marker = Load().value_or(EraseMarker());
  marker.MergeFrom(additions);
  return Save(marker);
}

void EraseMarkerStore::ClearIdentity() {
  std::optional<EraseMarker> marker = Load();
  if (!marker || !marker->identity) return;
  marker->identity = false;
  Save(*marker);
}

}  // namespace imtbl::audience
