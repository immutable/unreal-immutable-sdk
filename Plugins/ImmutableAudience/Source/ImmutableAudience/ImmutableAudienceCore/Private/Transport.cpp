#include "ImmutableAudienceCore/Transport.h"

#include <algorithm>
#include <random>

#include "ImmutableAudienceCore/Constants.h"

namespace imtbl::audience {
namespace {

std::vector<MessageRejection> ExtractRejections(const Value& parsed) {
  std::vector<MessageRejection> out;
  const Value* list = parsed.Find("rejections");
  if (!list || !list->AsArray()) return out;
  for (const Value& item : *list->AsArray()) {
    const Value* mid = item.Find("messageId");
    if (!mid || !mid->AsString()) continue;
    MessageRejection r;
    r.message_id = *mid->AsString();
    if (const Value* errs = item.Find("errors")) {
      if (const auto* arr = errs->AsArray()) {
        for (const Value& e : *arr) {
          auto str = [&](const char* k) {
            const Value* v = e.Find(k);
            return v && v->AsString() ? *v->AsString() : std::string();
          };
          r.errors.push_back({str("field"), str("code"), str("message")});
        }
      }
    }
    out.push_back(std::move(r));
  }
  return out;
}

std::vector<MessageRejection> RejectionsFromBody(const std::string& body, long long* rejected_count) {
  *rejected_count = 0;
  Value parsed;
  if (body.empty() || !Value::Parse(body, &parsed)) return {};
  if (const Value* r = parsed.Find("rejected")) {
    if (const auto* i = r->AsInt()) *rejected_count = *i;
  }
  return ExtractRejections(parsed);
}

std::string FormatHttpError(const char* prefix, int status, const std::string& body) {
  std::string s = std::string(prefix) + " with " + std::to_string(status);
  return body.empty() ? s : s + ": " + body;
}

}  // namespace

double RandomUnit() {
  static std::mt19937_64 gen{std::random_device{}()};
  return std::uniform_real_distribution<double>(0.0, 1.0)(gen);
}

std::chrono::milliseconds Jittered(std::chrono::milliseconds base, double unit) {
  unit = std::min(1.0, std::max(0.0, unit));
  return std::chrono::milliseconds(static_cast<long long>(static_cast<double>(base.count()) * (0.75 + 0.5 * unit)));
}

long long ParseRetryAfterSeconds(const std::string& header) {
  if (header.empty()) return -1;
  long long v = 0;
  for (char c : header) {
    if (c < '0' || c > '9') return -1;
    v = v * 10 + (c - '0');
    if (v > 86400LL * 365) return -1;
  }
  return v;
}

int Transport::BackoffMs() const {
  switch (consecutive_failures_) {
    case 0: return 0;
    case 1: return 5000;
    case 2: return 10000;
    case 3: return 20000;
    case 4: return 40000;
    default: return 60000;
  }
}

void Transport::SendBatch(std::size_t max_count, Done done) {
  const std::vector<std::string> batch = queue_.ReadBatch(std::min(max_count, batch_limit_));
  if (batch.empty()) {
    done(false);
    return;
  }
  std::string payload = "{\"messages\":[";
  std::size_t count = 0;
  for (const auto& name : batch) {
    std::string json;
    if (!queue_.ReadEvent(name, &json)) continue;  // deleted or locked between list and read
    if (count++ > 0) payload += ',';
    payload += json;
  }
  if (count == 0) {
    queue_.Delete(batch);
    done(true);
    return;
  }
  payload += "]}";

  HttpRequest req;
  req.method = "POST";
  req.url = url_;
  req.headers = {{kPublishableKeyHeader, key_}, {"Content-Type", "application/json"}};
  req.body = std::move(payload);
  std::weak_ptr<bool> alive = alive_;
  http_.Send(std::move(req), [this, alive, batch, done = std::move(done)](HttpResponse r) {
    if (alive.expired()) return;
    Handle(batch, r);
    done(true);
  });
}

void Transport::Handle(const std::vector<std::string>& batch, const HttpResponse& r) {
  if (r.network_error || r.status == 0) {
    RecordFailure();
    Notify(ErrorCode::kNetworkError, r.error.empty() ? "Network error" : r.error);
    return;
  }
  if (r.status >= 200 && r.status < 300) {
    long long rejected = 0;
    auto rejections = RejectionsFromBody(r.body, &rejected);
    queue_.Delete(batch);
    ResetBackoff();
    batch_limit_ = std::min<std::size_t>(batch_limit_ * 2, kMaxBatchSize);
    const long long count = std::max<long long>(rejected, static_cast<long long>(rejections.size()));
    if (count > 0) {
      Notify(ErrorCode::kValidationRejected,
             "Batch partially rejected: " + std::to_string(count) + " of " + std::to_string(batch.size()) +
                 " events dropped",
             std::move(rejections));
    }
    return;
  }
  if (r.status == 413) {
    if (batch.size() > 1) {
      batch_limit_ = std::max<std::size_t>(1, batch.size() / 2);  // kept; the caller sends again at once
      return;
    }
    queue_.Delete(batch);  // one event alone is too large: it can never be sent
    Notify(ErrorCode::kValidationRejected, FormatHttpError("Event dropped, too large", r.status, r.body));
    return;
  }
  if (r.status == 401 || r.status == 403) {
    RecordFailure();
    // A 403 can come from a firewall or proxy in front of the API, so it must not blame the key alone.
    const char* prefix = r.status == 401
                             ? "Unauthorized (check the publishable key), will retry"
                             : "Forbidden (check the publishable key, or a firewall or proxy may be blocking the API), will retry";
    Notify(ErrorCode::kFlushFailed, FormatHttpError(prefix, r.status, r.body));
    return;
  }
  if (r.status == 408 || r.status == 429) {
    const long long secs = ParseRetryAfterSeconds(r.retry_after);
    if (secs >= 0) {
      ++consecutive_failures_;
      next_attempt_ = clock_.NowUtc() + std::chrono::seconds(std::min<long long>(secs, 3600));  // a proxy must not mute telemetry for a year
    } else {
      RecordFailure();
    }
    return;
  }
  // 501 and 505 will never succeed on retry; the other 5xx codes are transient.
  if ((r.status >= 400 && r.status < 500) || r.status == 501 || r.status == 505) {
    long long ignored = 0;
    auto rejections = RejectionsFromBody(r.body, &ignored);
    queue_.Delete(batch);
    ResetBackoff();
    Notify(ErrorCode::kValidationRejected, FormatHttpError("Batch rejected", r.status, r.body), std::move(rejections));
    return;
  }
  RecordFailure();
  Notify(ErrorCode::kFlushFailed, FormatHttpError("Server error, will retry", r.status, r.body));
}

void Transport::RecordFailure() {
  const TimePoint now = clock_.NowUtc();
  if (next_attempt_ && now < *next_attempt_) return;  // inside a prior window; don't compound
  ++consecutive_failures_;
  next_attempt_ = now + Jittered(std::chrono::milliseconds(BackoffMs()), jitter_());
}

void Transport::ResetBackoff() {
  consecutive_failures_ = 0;
  next_attempt_.reset();
}

void Transport::Notify(ErrorCode code, std::string message, std::vector<MessageRejection> rejections) {
  if (on_error_) on_error_(AudienceError{code, std::move(message), std::move(rejections)});
}

}  // namespace imtbl::audience
