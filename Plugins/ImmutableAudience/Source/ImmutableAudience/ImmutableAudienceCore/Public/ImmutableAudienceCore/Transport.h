#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "ImmutableAudienceCore/EventQueue.h"
#include "ImmutableAudienceCore/Ports.h"
#include "ImmutableAudienceCore/Types.h"

namespace imtbl::audience {

// Uniform [0, 1) from a process-wide generator.
double RandomUnit();
// base * (0.75 .. 1.25): unit 0 gives -25%, 0.5 gives base, just under 1 gives +25%.
std::chrono::milliseconds Jittered(std::chrono::milliseconds base, double unit);

// Sends one batch from the on-disk queue per call. Status handling (Unity's, plus the changes marked +):
//   2xx        delete batch (report rejected messages), reset backoff
//   408, 429   keep batch, honour Retry-After (seconds), else backoff (+408)
//   401, 403   keep batch, backoff, report: a bad key or a clock/proxy problem is not the events' fault (+)
//   413        halve the batch and retry at once; a single event that is still too large is dropped (+)
//   other 4xx, 501, 505
//              delete batch (the payload is bad or the server cannot ever take it), reset backoff, report
//   other      keep batch, backoff, report
//   no response: keep batch, backoff, report
// Backoff is 5/10/20/40/60 s with +-25% jitter (+). Kept batches age out of the queue after 30 days.
class Transport {
 public:
  using TimePoint = std::chrono::system_clock::time_point;
  // consumed is false when the queue was empty (nothing was sent).
  using Done = std::function<void(bool consumed)>;

  // jitter returns a uniform value in [0, 1); empty = RandomUnit.
  Transport(EventQueue& queue, IHttpClient& http, IClock& clock, std::string url, std::string publishable_key,
            std::function<void(const AudienceError&)> on_error, std::function<double()> jitter = nullptr)
      : queue_(queue), http_(http), clock_(clock), url_(std::move(url)), key_(std::move(publishable_key)),
        on_error_(std::move(on_error)), jitter_(jitter ? std::move(jitter) : std::function<double()>(RandomUnit)) {}

  void SendBatch(std::size_t max_count, Done done);

  bool InBackoffWindow() const { return next_attempt_ && clock_.NowUtc() < *next_attempt_; }
  std::optional<TimePoint> NextAttemptAt() const { return next_attempt_; }
  int BackoffMs() const;  // the schedule's base value, before jitter
  std::size_t BatchLimit() const { return batch_limit_; }

 private:
  void Handle(const std::vector<std::string>& batch, const HttpResponse& r);
  void RecordFailure();
  void ResetBackoff();
  void Notify(ErrorCode code, std::string message, std::vector<MessageRejection> rejections = {});

  EventQueue& queue_;
  IHttpClient& http_;
  IClock& clock_;
  std::string url_, key_;
  std::function<void(const AudienceError&)> on_error_;
  std::function<double()> jitter_;
  std::size_t batch_limit_ = kMaxBatchSize;  // halved by 413, doubled back by successes
  // Callbacks check this so a response arriving after destruction is ignored.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  int consecutive_failures_ = 0;
  std::optional<TimePoint> next_attempt_;
};

// Parses the Retry-After header as delta-seconds. HTTP-date values are not supported
// (Unity does); they fall back to the default backoff. Returns -1 if absent or unusable.
long long ParseRetryAfterSeconds(const std::string& header);

}  // namespace imtbl::audience
