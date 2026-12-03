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

// Sends one batch from the on-disk queue per call. Status handling matches Unity:
//   2xx   delete batch (report rejected messages), reset backoff
//   429   keep batch, honour Retry-After (seconds), else backoff
//   4xx   delete batch (the payload is bad), reset backoff, report
//   other keep batch, backoff, report
//   no response: keep batch, backoff, report
class Transport {
 public:
  using TimePoint = std::chrono::system_clock::time_point;
  // consumed is false when the queue was empty (nothing was sent).
  using Done = std::function<void(bool consumed)>;

  Transport(EventQueue& queue, IHttpClient& http, IClock& clock, std::string url, std::string publishable_key,
            std::function<void(const AudienceError&)> on_error)
      : queue_(queue), http_(http), clock_(clock), url_(std::move(url)), key_(std::move(publishable_key)),
        on_error_(std::move(on_error)) {}

  void SendBatch(std::size_t max_count, Done done);

  bool InBackoffWindow() const { return next_attempt_ && clock_.NowUtc() < *next_attempt_; }
  std::optional<TimePoint> NextAttemptAt() const { return next_attempt_; }
  int BackoffMs() const;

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
  // Callbacks check this so a response arriving after destruction is ignored.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  int consecutive_failures_ = 0;
  std::optional<TimePoint> next_attempt_;
};

// Parses the Retry-After header as delta-seconds. HTTP-date values are not supported
// (Unity does); they fall back to the default backoff. Returns -1 if absent or unusable.
long long ParseRetryAfterSeconds(const std::string& header);

}  // namespace imtbl::audience
