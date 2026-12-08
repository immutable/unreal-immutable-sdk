#include "ImmutableAudienceCore/Autocapture.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>

namespace imtbl::audience {
namespace {

constexpr AutocaptureGroup kAllGroups[] = {AutocaptureGroup::kScenes, AutocaptureGroup::kFirstLaunch,
                                           AutocaptureGroup::kAppUpdated, AutocaptureGroup::kButtonClicks};

const char* const kBuiltInEvents[] = {"game_launch",
                                      "session_start",
                                      "session_end",
                                      "session_heartbeat",
                                      "tracking_authorization_changed",
                                      "install_referrer_received"};

bool OwnsName(AutocaptureGroup group, const std::string& name) {
  switch (group) {
    case AutocaptureGroup::kScenes: return name == kSceneLoaded || name == kSceneUnloaded;
    case AutocaptureGroup::kFirstLaunch: return name == kFirstLaunchEvent;
    case AutocaptureGroup::kAppUpdated: return name == kAppUpdatedEvent;
    case AutocaptureGroup::kButtonClicks: return name == kButtonClicked;
  }
  return false;
}

// Stable position in [0, 1) for a session and group. std::hash differs between platforms, so the characters are
// hashed here (FNV-1a, then a finaliser), the same way Unity does it.
double Bucket(const std::string& session_id, AutocaptureGroup group) {
  std::uint32_t h = 2166136261u;
  for (unsigned char c : session_id) {
    h ^= c;
    h *= 16777619u;
  }
  h ^= static_cast<std::uint32_t>(group);
  h *= 16777619u;
  h ^= h >> 16;
  h *= 0x85ebca6bu;
  h ^= h >> 13;
  h *= 0xc2b2ae35u;
  h ^= h >> 16;
  return h / 4294967296.0;
}

}  // namespace

ConsentLevel MinimumConsent(AutocaptureGroup) { return ConsentLevel::kAnonymous; }

const char* GroupLabel(AutocaptureGroup group) {
  switch (group) {
    case AutocaptureGroup::kScenes: return "level events";
    case AutocaptureGroup::kFirstLaunch: return "first launch";
    case AutocaptureGroup::kAppUpdated: return "app updated";
    case AutocaptureGroup::kButtonClicks: return "button clicks";
  }
  return "";
}

AutocaptureLimiter::AutocaptureLimiter(const AutocaptureConfig& config) {
  auto snapshot = [](const AutocaptureGroupConfig& g) {
    Settings s;
    s.enabled = g.enabled;
    s.max = std::max(0, g.max_events_per_session);
    s.rate = std::isnan(g.session_sample_rate) ? 0.0 : std::min(1.0, std::max(0.0, g.session_sample_rate));
    return s;
  };
  settings_[AutocaptureGroup::kScenes] = snapshot(config.scenes);
  settings_[AutocaptureGroup::kFirstLaunch] = snapshot(config.first_launch);
  settings_[AutocaptureGroup::kAppUpdated] = snapshot(config.app_updated);
  settings_[AutocaptureGroup::kButtonClicks] = snapshot(config.button_clicks);
}

bool AutocaptureLimiter::IsEnabled(AutocaptureGroup group) const {
  const auto it = settings_.find(group);
  return it != settings_.end() && it->second.enabled;
}

AutocaptureLimiter::Admission AutocaptureLimiter::TryAdmit(AutocaptureGroup group, ConsentLevel consent,
                                                           const std::string& session_id) {
  const auto it = settings_.find(group);
  if (it == settings_.end() || !it->second.enabled) return {};
  if (consent < MinimumConsent(group)) return {};
  const Settings& settings = it->second;

  SessionState& state = sessions_[group];
  if (!state.seen || state.session_id != session_id) {
    state.seen = true;
    state.session_id = session_id;
    state.count = 0;
    state.cap_warned = false;
    state.sampled_in = settings.rate >= 1.0 || (settings.rate > 0.0 && Bucket(session_id, group) < settings.rate);
  }
  if (!state.sampled_in) return {};
  if (state.count >= settings.max) {
    Admission dropped;
    dropped.first_time_limited = !state.cap_warned;
    state.cap_warned = true;
    return dropped;
  }
  ++state.count;
  Admission admitted;
  admitted.allowed = true;
  return admitted;
}

bool AutocaptureLimiter::NoteNameClash(const std::string& event_name, ConsentLevel consent, AutocaptureGroup* group) {
  for (const AutocaptureGroup candidate : kAllGroups) {
    if (!OwnsName(candidate, event_name)) continue;
    if (!IsEnabled(candidate) || consent < MinimumConsent(candidate)) return false;
    *group = candidate;
    return clash_warned_.insert(event_name).second;
  }
  return false;
}

bool AutocaptureLimiter::NoteBuiltInClash(const std::string& event_name, ConsentLevel consent) {
  if (std::find(std::begin(kBuiltInEvents), std::end(kBuiltInEvents), event_name) == std::end(kBuiltInEvents)) return false;
  if (!CanTrack(consent)) return false;
  return clash_warned_.insert(event_name).second;
}

std::string SceneTracker::RecordLoad(const std::string& scene_name, bool additive) {
  std::string previous = screen_;
  if (!additive) {
    screen_ = scene_name;
    additive_.clear();  // a new map removes the old map's sublevels without telling anyone
  }
  return previous;
}

void SceneTracker::TrackAdditive(long long handle, const std::string& scene_name) { additive_[handle] = scene_name; }

void SceneTracker::Untrack(long long handle) { additive_.erase(handle); }

bool SceneTracker::TryRecordUnload(long long handle, std::string* scene_name) {
  const auto it = additive_.find(handle);
  if (it == additive_.end()) return false;
  *scene_name = it->second;
  additive_.erase(it);
  return true;
}

void SceneTracker::Reset() {
  screen_.clear();
  additive_.clear();
}

}  // namespace imtbl::audience
