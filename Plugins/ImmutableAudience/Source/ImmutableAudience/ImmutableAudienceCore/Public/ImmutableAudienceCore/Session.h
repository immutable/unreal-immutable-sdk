#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <string>

#include "ImmutableAudienceCore/Constants.h"
#include "ImmutableAudienceCore/Ports.h"
#include "ImmutableAudienceCore/Value.h"

namespace imtbl::audience {

// Emits session_start / session_heartbeat / session_end. duration_sec is engagement time
// (pause excluded). No timers: the owner calls Tick() regularly.
class Session {
 public:
  using TimePoint = std::chrono::system_clock::time_point;
  using TrackFn = std::function<void(const std::string& event, Value properties, const std::string& session_id,
                                     std::optional<TimePoint> timestamp)>;

  static constexpr std::chrono::seconds kHeartbeatInterval{60};

  // A pause longer than pause_timeout rolls the session.
  Session(IClock& clock, IIdGenerator& ids, TrackFn track,
          std::chrono::seconds pause_timeout = std::chrono::seconds(kDefaultPauseTimeoutSeconds))
      : clock_(clock), ids_(ids), track_(std::move(track)), pause_timeout_(pause_timeout) {}

  void Start();
  void Pause();
  void Resume();
  // timestamp backdates session_end; default is the pause time if paused, else now.
  void End(std::optional<TimePoint> timestamp = std::nullopt);
  void Tick();

  bool active() const { return !id_.empty(); }
  const std::string& id() const { return id_; }

 private:
  long long EngagedSeconds() const;

  IClock& clock_;
  IIdGenerator& ids_;
  TrackFn track_;
  std::chrono::seconds pause_timeout_;
  std::string id_;
  TimePoint start_{}, last_heartbeat_{};
  std::optional<TimePoint> paused_at_;
  std::chrono::system_clock::duration accumulated_pause_{};
};

}  // namespace imtbl::audience
