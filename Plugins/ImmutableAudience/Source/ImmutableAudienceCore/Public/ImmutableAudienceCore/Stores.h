#pragma once

// Small persisted state: consent level, anonymous/device ids, last-seen game version.
// File names and formats match the Unity SDK (imtbl_audience/...).
#include <optional>
#include <string>

#include "ImmutableAudienceCore/Ports.h"
#include "ImmutableAudienceCore/Types.h"

namespace imtbl::audience {

inline constexpr const char* kRootDir = "imtbl_audience";
inline constexpr const char* kConsentFile = "imtbl_audience/consent";
inline constexpr const char* kIdentityFile = "imtbl_audience/identity";
inline constexpr const char* kAppVersionFile = "imtbl_audience/app_version";
inline constexpr const char* kQueueDir = "imtbl_audience/queue";

class ConsentStore {
 public:
  explicit ConsentStore(IFileStore& files) : files_(files) {}
  bool Save(ConsentLevel level);
  // Empty on missing, malformed or unreadable file.
  std::optional<ConsentLevel> Load();

 private:
  IFileStore& files_;
};

// Anonymous id + device id. The device id survives RotateAnonymous (logout) and both are
// wiped by Reset (opt-out). On a failed write the ids still live in memory for this run.
class IdentityStore {
 public:
  IdentityStore(IFileStore& files, IIdGenerator& ids) : files_(files), ids_(ids) {}

  // Existing anonymous id without creating one. Empty if none.
  std::string Peek();
  // Empty when consent is None.
  std::string AnonymousId(ConsentLevel consent);
  std::string DeviceId(ConsentLevel consent);
  void RotateAnonymous();
  void Reset();
  void ClearCache();

 private:
  void LoadOrGenerate();
  void Persist();

  IFileStore& files_;
  IIdGenerator& ids_;
  std::string anon_, device_;
};

enum class LaunchKind { kNone, kFirstLaunch, kUpdated };

// Compares the running game version with the one saved on the previous launch.
class VersionTracker {
 public:
  explicit VersionTracker(IFileStore& files) : files_(files) {}
  // Saves current_version; an existing player seen for the first time is recorded silently.
  LaunchKind Observe(const std::string& current_version, bool had_prior_state, std::string* previous_version);

 private:
  IFileStore& files_;
};

}  // namespace imtbl::audience
