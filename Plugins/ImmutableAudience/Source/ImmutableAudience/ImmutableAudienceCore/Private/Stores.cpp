#include "ImmutableAudienceCore/Stores.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "ImmutableAudienceCore/Constants.h"
#include "Strings.h"

namespace imtbl::audience {

bool ConsentStore::Save(ConsentLevel level) {
  return files_.WriteAtomic(kConsentFile, std::to_string(static_cast<int>(level)));
}

bool ConsentStore::TryOverwrite(ConsentLevel level) {
  return files_.WriteInPlace(kConsentFile, std::to_string(static_cast<int>(level)));
}

void ConsentStore::Clear() {
  files_.Remove(kConsentFile);
  files_.Remove(std::string(kConsentFile) + ".tmp");  // Load would read it back
}

namespace {
std::optional<ConsentLevel> ParseConsent(const std::string& raw) {
  const std::string text = Trim(raw);
  if (text == "0") return ConsentLevel::kNone;
  if (text == "1") return ConsentLevel::kAnonymous;
  if (text == "2") return ConsentLevel::kFull;
  return std::nullopt;
}
}  // namespace

void ConsentStore::RemoveUnfinishedWrite() { files_.Remove(std::string(kConsentFile) + ".tmp"); }

std::optional<ConsentLevel> ConsentStore::Load() {
  std::string text;
  // A .tmp exists only between the write and the replace, so a whole one is newer than the main file.
  if (files_.ReadAll(std::string(kConsentFile) + ".tmp", &text)) {
    if (const auto level = ParseConsent(text)) return level;
  }
  if (!files_.ReadAll(kConsentFile, &text)) return std::nullopt;
  return ParseConsent(text);
}

std::string ConsentSyncStore::Add(const std::string& body) {
  using namespace std::chrono;
  const long long micros = duration_cast<microseconds>(clock_.NowUtc().time_since_epoch()).count();
  char name[48];
  std::snprintf(name, sizeof name, "%020lld_%06llu.json", micros < 0 ? 0 : micros, seq_++);
  return files_.WriteAtomic(std::string(kConsentSyncDir) + "/" + name, body) ? name : std::string();
}

std::vector<ConsentSyncStore::Pending> ConsentSyncStore::Load() {
  using namespace std::chrono;
  const long long now = duration_cast<microseconds>(clock_.NowUtc().time_since_epoch()).count();
  const long long oldest = now - duration_cast<microseconds>(hours(24 * kStaleEventDays)).count();
  std::vector<std::string> names;
  files_.List(kConsentSyncDir, &names);
  std::sort(names.begin(), names.end());
  const std::optional<EraseMarker> marker = markers_.Load();
  std::vector<Pending> out;
  for (const auto& n : names) {
    if (marker && marker->synced_files.count(n) != 0) continue;  // delivered already, only its delete is left
    const std::string path = std::string(kConsentSyncDir) + "/" + n;
    if (n.size() > 4 && n.compare(n.size() - 4, 4, ".tmp") == 0) {  // an unfinished write still holds the anonymous id
      files_.Remove(path);
      continue;
    }
    if (n.size() < 6 || n.compare(n.size() - 5, 5, ".json") != 0) continue;
    std::string body;
    Value v;
    const bool ok = files_.ReadAll(path, &body) && Value::Parse(body, &v) && v.IsObject() && v.Find("status") &&
                    std::strtoll(n.c_str(), nullptr, 10) >= oldest;
    if (ok) {
      out.push_back({n, std::move(body)});
    } else {
      files_.Remove(path);
    }
  }
  return out;
}

bool ConsentSyncStore::Remove(const std::string& name) {
  return name.empty() || files_.Remove(std::string(kConsentSyncDir) + "/" + name);
}

bool ConsentSyncStore::Retire(const std::string& name, bool* recorded) {
  *recorded = true;
  if (Remove(name)) return true;
  EraseMarker stuck;
  stuck.synced_files.insert(name);
  *recorded = markers_.Add(stuck);
  return false;
}

void ConsentSyncStore::DeleteNamed(const std::set<std::string>& names, std::set<std::string>* survivors) {
  for (const auto& n : names) {
    if (!Remove(n)) survivors->insert(n);
  }
}

bool IdentityStore::ErasePending() {
  const std::optional<EraseMarker> marker = erase_.Load();
  return marker && (marker->identity || marker->unknown);
}

bool IdentityStore::ReadFile(std::string* content) {
  if (ErasePending()) return false;  // the file holds ids the player asked to have deleted
  // A .tmp exists only between the write and the replace, so a whole one is newer than the main file. It counts only
  // when whole: a crash while it was written leaves a fragment, and a fragment must never be taken for an id.
  std::string tmp;
  Value v;
  if (files_.ReadAll(std::string(kIdentityFile) + ".tmp", &tmp) && Value::Parse(Trim(tmp), &v)) {
    const Value* anon = v.Find("anonymousId");
    const Value* device = v.Find("deviceId");
    if (anon && anon->AsString() && !anon->AsString()->empty() && device && device->AsString() &&
        !device->AsString()->empty()) {
      *content = tmp;
      return true;
    }
  }
  return files_.ReadAll(kIdentityFile, content);
}

bool IdentityStore::RemoveFile() {
  // The .tmp goes too, or an erased id would come back through ReadFile.
  const std::string tmp = std::string(kIdentityFile) + ".tmp";
  files_.Remove(kIdentityFile);
  files_.Remove(tmp);
  return !files_.Exists(kIdentityFile) && !files_.Exists(tmp);
}

std::string IdentityStore::Peek() {
  if (!anon_.empty()) return anon_;
  std::string content;
  if (!ReadFile(&content)) return "";
  content = Trim(content);
  Value v;
  if (!content.empty() && content[0] == '{' && Value::Parse(content, &v)) {
    if (const Value* a = v.Find("anonymousId")) {
      if (const std::string* s = a->AsString()) anon_ = *s;
    }
  } else {
    anon_ = content;  // legacy plain-UUID file
  }
  return anon_;
}

std::string IdentityStore::AnonymousId(ConsentLevel consent) {
  if (!CanTrack(consent)) return "";
  if (anon_.empty()) LoadOrGenerate();
  return anon_;
}

std::string IdentityStore::DeviceId(ConsentLevel consent) {
  if (!CanTrack(consent)) return "";
  if (device_.empty()) LoadOrGenerate();
  return device_;
}

void IdentityStore::LoadOrGenerate() {
  std::string content;
  std::string anon, device;
  if (ReadFile(&content)) {
    content = Trim(content);
    Value v;
    if (!content.empty() && content[0] == '{' && Value::Parse(content, &v)) {
      if (const Value* a = v.Find("anonymousId")) if (const std::string* s = a->AsString()) anon = *s;
      if (const Value* d = v.Find("deviceId")) if (const std::string* s = d->AsString()) device = *s;
    } else if (!content.empty()) {
      anon = content;  // legacy format: keep the id, mint a device id, migrate the file
    }
    if (!anon.empty() && !device.empty()) {
      anon_ = anon;
      device_ = device;
      return;
    }
  }
  anon_ = anon.empty() ? ids_.NewId() : anon;
  device_ = device.empty() ? ids_.NewId() : device;
  Persist();  // a failed write leaves the in-memory ids for this run
}

void IdentityStore::Persist() {
  Value v = Value::MakeObject();
  v.Set("anonymousId", anon_).Set("deviceId", device_);
  // Once the new ids are on disk over the erased ones, the file no longer needs to be ignored.
  if (files_.WriteAtomic(kIdentityFile, v.ToJson())) erase_.ClearIdentity();
}

void IdentityStore::RotateAnonymous() {
  if (device_.empty()) {
    std::string content;
    Value v;
    if (ReadFile(&content) && Value::Parse(Trim(content), &v)) {
      if (const Value* d = v.Find("deviceId")) if (const std::string* s = d->AsString()) device_ = *s;
    }
  }
  anon_.clear();
  if (device_.empty()) {
    RemoveFile();  // nothing to preserve; next use regenerates both
    return;
  }
  anon_ = ids_.NewId();
  Persist();
}

bool IdentityStore::Reset() {
  anon_.clear();
  device_.clear();
  return RemoveFile();
}

void IdentityStore::ClearCache() {
  anon_.clear();
  device_.clear();
}

LaunchKind VersionTracker::Observe(const std::string& current, bool had_prior_state, std::string* previous_version) {
  if (current.empty()) return LaunchKind::kNone;
  std::string previous;
  // Main file only, unlike consent and identity: a stale value only repeats update events, not a privacy promise.
  const bool has_previous = files_.ReadAll(kAppVersionFile, &previous) && !(previous = Trim(previous)).empty();
  if (has_previous && previous == current) return LaunchKind::kNone;
  files_.WriteAtomic(kAppVersionFile, current);  // a failed write may repeat the event; better than never
  if (has_previous) {
    *previous_version = previous;
    return LaunchKind::kUpdated;
  }
  return had_prior_state ? LaunchKind::kNone : LaunchKind::kFirstLaunch;
}

}  // namespace imtbl::audience
