#pragma once

// Rules for the events the SDK sends on its own (the switches and limits are Config::autocapture). Names, defaults
// and rules match Unity's AutocaptureConfig and AutocaptureLimiter. An Unreal map is a Unity scene, so the level
// group sends scene_loaded and scene_unloaded.
#include <map>
#include <set>
#include <string>

#include "ImmutableAudienceCore/Types.h"

namespace imtbl::audience {

enum class AutocaptureGroup { kScenes, kFirstLaunch, kAppUpdated, kButtonClicks };

inline constexpr const char* kSceneLoaded = "scene_loaded";
inline constexpr const char* kSceneUnloaded = "scene_unloaded";
inline constexpr const char* kFirstLaunchEvent = "first_launch";
inline constexpr const char* kAppUpdatedEvent = "app_updated";
inline constexpr const char* kButtonClicked = "button_clicked";
inline constexpr const char* kButtonElementType = "button";

// Lowest consent a group may capture at. Never None.
ConsentLevel MinimumConsent(AutocaptureGroup group);
// What the group is called in settings, for the duplicate warning.
const char* GroupLabel(AutocaptureGroup group);

// Decides whether an automatic event may be captured: group switch, minimum consent, session sampling, then the
// per-session cap. Settings are copied at construction. A new session id starts a fresh cap and a fresh sampling
// decision. Single-threaded, like the rest of the core.
class AutocaptureLimiter {
 public:
  explicit AutocaptureLimiter(const AutocaptureConfig& config);

  bool IsEnabled(AutocaptureGroup group) const;

  struct Admission {
    bool allowed = false;
    bool first_time_limited = false;  // the first event this session dropped by the cap, so the caller logs once
  };
  Admission TryAdmit(AutocaptureGroup group, ConsentLevel consent, const std::string& session_id);

  // True once per name when a game's own Track uses the name of a group that is on at this consent level.
  bool NoteNameClash(const std::string& event_name, ConsentLevel consent, AutocaptureGroup* group);
  // True once per name for the events the SDK always sends (game_launch, session events, ...).
  bool NoteBuiltInClash(const std::string& event_name, ConsentLevel consent);

 private:
  struct Settings {
    bool enabled = false;
    int max = 0;
    double rate = 1.0;
  };
  struct SessionState {
    std::string session_id;
    bool seen = false;
    int count = 0;
    bool sampled_in = false;
    bool cap_warned = false;
  };

  std::map<AutocaptureGroup, Settings> settings_;
  std::map<AutocaptureGroup, SessionState> sessions_;
  std::set<std::string> clash_warned_;
};

// Remembers the current screen (the last single-mode level) and which additive levels were reported as loaded, so
// a close can be reported and a load can say where the player came from.
class SceneTracker {
 public:
  // Records a load and returns the screen that was current before it, empty if none. A single-mode load also forgets
  // the open additive levels, since a new map takes the old map's sublevels with it.
  std::string RecordLoad(const std::string& scene_name, bool additive);
  // Starts tracking an additive level whose load event was sent.
  void TrackAdditive(long long handle, const std::string& scene_name);
  // Drops a handle left over from a level that was never reported as removed.
  void Untrack(long long handle);
  // True, with the name, when the level was a tracked additive one. Each handle reports once.
  bool TryRecordUnload(long long handle, std::string* scene_name);
  void ForgetAdditive() { additive_.clear(); }
  // Forgets everything, including the current screen.
  void Reset();
  const std::string& screen() const { return screen_; }

 private:
  std::map<long long, std::string> additive_;
  std::string screen_;
};

}  // namespace imtbl::audience
