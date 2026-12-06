#pragma once

#include <chrono>
#include <optional>
#include <string>

#include "ImmutableAudienceCore/Ports.h"
#include "ImmutableAudienceCore/Value.h"

namespace imtbl::audience {

struct BuilderEnv {
  IClock& clock;
  IIdGenerator& ids;
  std::string library_version;
  bool test_mode = false;
};

// Empty string means "absent", matching the Unity SDK's IsNullOrEmpty checks.
struct Identity {
  std::string anonymous_id;
  std::string user_id;
  std::string identity_type;
  std::string device_id;
  std::string session_id;
};

Value BuildTrack(const BuilderEnv& env, const std::string& event_name, const Identity& who,
                 const std::string& consent_level, const Value& properties = Value(),
                 std::optional<std::chrono::system_clock::time_point> timestamp = std::nullopt);
Value BuildIdentify(const BuilderEnv& env, const Identity& who, const std::string& consent_level,
                    const Value& traits = Value());
Value BuildAlias(const BuilderEnv& env, const std::string& from_id, const std::string& from_type,
                 const std::string& to_id, const std::string& to_type, const Identity& who,
                 const std::string& consent_level);

// "2026-01-02T03:04:05.1234560Z": same shape as .NET's ToString("o") for UTC.
std::string FormatTimestamp(std::chrono::system_clock::time_point t);

}  // namespace imtbl::audience
