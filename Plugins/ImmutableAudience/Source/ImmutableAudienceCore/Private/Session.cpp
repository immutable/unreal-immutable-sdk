#include "ImmutableAudienceCore/Session.h"

#include <cmath>

namespace imtbl::audience {

void Session::Start() {
  id_ = ids_.NewId();
  start_ = last_heartbeat_ = clock_.NowUtc();
  paused_at_.reset();
  accumulated_pause_ = {};
  Value props = Value::MakeObject();
  props.Set("session_id", id_);
  track_("session_start", std::move(props), id_, std::nullopt);
}

void Session::Pause() {
  if (!active() || paused_at_) return;  // keep the original anchor
  paused_at_ = clock_.NowUtc();
}

void Session::Resume() {
  if (!active() || !paused_at_) return;
  const TimePoint paused_at = *paused_at_;
  auto pause = clock_.NowUtc() - paused_at;
  paused_at_.reset();
  if (pause < std::chrono::system_clock::duration::zero()) pause = {};  // clock rewind
  accumulated_pause_ += pause;
  if (pause > pause_timeout_) {
    End(paused_at);
    Start();
  }
}

void Session::End(std::optional<TimePoint> timestamp) {
  if (!active()) return;
  const std::string id = id_;
  const long long duration = EngagedSeconds();
  const std::optional<TimePoint> ended = timestamp ? timestamp : paused_at_;
  id_.clear();
  paused_at_.reset();
  accumulated_pause_ = {};
  Value props = Value::MakeObject();
  props.Set("session_id", id).Set("duration_sec", static_cast<std::int64_t>(duration));
  track_("session_end", std::move(props), id, ended);
}

void Session::Tick() {
  if (!active() || paused_at_) return;
  const TimePoint now = clock_.NowUtc();
  if (now - last_heartbeat_ < kHeartbeatInterval) return;
  last_heartbeat_ = now;
  Value props = Value::MakeObject();
  props.Set("session_id", id_).Set("duration_sec", static_cast<std::int64_t>(EngagedSeconds()));
  track_("session_heartbeat", std::move(props), id_, std::nullopt);
}

long long Session::EngagedSeconds() const {
  const TimePoint now = clock_.NowUtc();
  auto live_pause = paused_at_ ? now - *paused_at_ : std::chrono::system_clock::duration::zero();
  if (live_pause < std::chrono::system_clock::duration::zero()) live_pause = {};
  const double secs = std::chrono::duration<double>((now - start_) - accumulated_pause_ - live_pause).count();
  if (secs < 0) return 0;
  return std::llround(secs);  // rounds half away from zero, like Unity's MidpointRounding.AwayFromZero
}

}  // namespace imtbl::audience
