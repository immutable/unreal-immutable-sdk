#include "ImmutableAudienceCore/Stores.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "ImmutableAudienceCore/Constants.h"
#include "Strings.h"

namespace imtbl::audience {
namespace {

}  // namespace

bool ConsentStore::Save(ConsentLevel level) {
  return files_.WriteAtomic(kConsentFile, std::to_string(static_cast<int>(level)));
}

std::optional<ConsentLevel> ConsentStore::Load() {
  std::string text;
  // A crash between "delete the old file" and "move the new one in" (Windows cannot replace atomically) leaves the
  // complete new value in the .tmp file; it is the latest choice, so use it.
  if (!files_.ReadAll(kConsentFile, &text) && !files_.ReadAll(std::string(kConsentFile) + ".tmp", &text)) return std::nullopt;
  text = Trim(text);
  if (text == "0") return ConsentLevel::kNone;
  if (text == "1") return ConsentLevel::kAnonymous;
  if (text == "2") return ConsentLevel::kFull;
  return std::nullopt;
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
  std::vector<std::string> names = files_.List(kConsentSyncDir);
  std::sort(names.begin(), names.end());
  std::vector<Pending> out;
  for (const auto& n : names) {
    if (n.size() < 6 || n.compare(n.size() - 5, 5, ".json") != 0) continue;  // also skips leftover .tmp files
    std::string body;
    Value v;
    const std::string path = std::string(kConsentSyncDir) + "/" + n;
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

void ConsentSyncStore::Remove(const std::string& name) {
  if (!name.empty()) files_.Remove(std::string(kConsentSyncDir) + "/" + name);
}

std::string IdentityStore::Peek() {
  if (!anon_.empty()) return anon_;
  std::string content;
  if (!files_.ReadAll(kIdentityFile, &content)) return "";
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
  if (files_.ReadAll(kIdentityFile, &content)) {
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
  files_.WriteAtomic(kIdentityFile, v.ToJson());
}

void IdentityStore::RotateAnonymous() {
  if (device_.empty()) {
    std::string content;
    Value v;
    if (files_.ReadAll(kIdentityFile, &content) && Value::Parse(Trim(content), &v)) {
      if (const Value* d = v.Find("deviceId")) if (const std::string* s = d->AsString()) device_ = *s;
    }
  }
  anon_.clear();
  if (device_.empty()) {
    files_.Remove(kIdentityFile);  // nothing to preserve; next use regenerates both
    return;
  }
  anon_ = ids_.NewId();
  Persist();
}

void IdentityStore::Reset() {
  anon_.clear();
  device_.clear();
  files_.Remove(kIdentityFile);
}

void IdentityStore::ClearCache() {
  anon_.clear();
  device_.clear();
}

LaunchKind VersionTracker::Observe(const std::string& current, bool had_prior_state, std::string* previous_version) {
  if (current.empty()) return LaunchKind::kNone;
  std::string previous;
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
