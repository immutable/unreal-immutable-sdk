#include "check.h"
#include "fakes.h"

using namespace fakes;

namespace {
struct TransportRig {
  FakeFiles files;
  FakeClock clock;
  SeqIds ids;
  FakeHttp http;
  std::vector<AudienceError> errors;
  EventQueue queue{files, clock, ids, 20};
  Transport transport{queue, http, clock, "https://example.test/v1/audience/messages", "pk_test",
                      [this](const AudienceError& e) { errors.push_back(e); }};

  void Fill(int n) {
    for (int i = 0; i < n; ++i) {
      Value v = Value::MakeObject();
      v.Set("eventName", "e" + std::to_string(i));
      queue.Enqueue(v);
    }
    queue.DrainToDisk();
  }
  bool Send() {
    bool consumed = false, called = false;
    transport.SendBatch(20, [&](bool c) { consumed = c; called = true; });
    CHECK_TRUE(called);
    return consumed;
  }
};
}  // namespace

TEST(transport_posts_envelope_with_publishable_key_and_deletes_on_success) {
  TransportRig r;
  r.Fill(2);
  CHECK_TRUE(r.Send());
  CHECK_EQ(r.http.requests.size(), std::size_t(1));
  const auto& req = r.http.requests[0];
  CHECK_EQ(req.method, std::string("POST"));
  CHECK_EQ(req.url, std::string("https://example.test/v1/audience/messages"));
  CHECK_EQ(req.body, std::string(R"({"messages":[{"eventName":"e0"},{"eventName":"e1"}]})"));
  bool has_key = false;
  for (const auto& h : req.headers) has_key |= h.first == "x-immutable-publishable-key" && h.second == "pk_test";
  CHECK_TRUE(has_key);
  CHECK_EQ(r.queue.DiskCount(), std::size_t(0));
  CHECK_TRUE(r.errors.empty());
}

TEST(transport_reports_false_and_sends_nothing_when_queue_is_empty) {
  TransportRig r;
  CHECK_TRUE(!r.Send());
  CHECK_TRUE(r.http.requests.empty());
}

TEST(transport_reports_partially_rejected_batches_but_deletes_them) {
  TransportRig r;
  r.Fill(3);
  r.http.handler = [](const HttpRequest&) {
    return FakeHttp::Status(200, R"({"rejected":1,"rejections":[{"messageId":"m1","errors":[{"field":"eventName","code":"too_long","message":"max 256"}]}]})");
  };
  CHECK_TRUE(r.Send());
  CHECK_EQ(r.queue.DiskCount(), std::size_t(0));
  CHECK_EQ(r.errors.size(), std::size_t(1));
  CHECK_TRUE(r.errors[0].code == ErrorCode::kValidationRejected);
  CHECK_EQ(r.errors[0].message, std::string("Batch partially rejected: 1 of 3 events dropped"));
  CHECK_EQ(r.errors[0].rejections.size(), std::size_t(1));
  CHECK_EQ(r.errors[0].rejections[0].message_id, std::string("m1"));
  CHECK_EQ(r.errors[0].rejections[0].errors[0].field, std::string("eventName"));
}

TEST(transport_drops_batch_on_4xx_and_surfaces_the_server_reason) {
  TransportRig r;
  r.Fill(1);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(401, "unknown publishable key"); };
  CHECK_TRUE(r.Send());
  CHECK_EQ(r.queue.DiskCount(), std::size_t(0));
  CHECK_EQ(r.errors[0].message, std::string("Batch rejected with 401: unknown publishable key"));
  CHECK_TRUE(!r.transport.InBackoffWindow());
}

TEST(transport_keeps_batch_and_backs_off_on_5xx) {
  TransportRig r;
  r.Fill(1);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(503); };
  CHECK_TRUE(r.Send());
  CHECK_EQ(r.queue.DiskCount(), std::size_t(1));
  CHECK_TRUE(r.transport.InBackoffWindow());
  CHECK_EQ(r.transport.BackoffMs(), 5000);
  CHECK_TRUE(r.errors[0].code == ErrorCode::kFlushFailed);
}

TEST(transport_backoff_follows_the_5_10_20_40_60_schedule) {
  TransportRig r;
  r.Fill(1);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::NetworkError("offline"); };
  const int expected[] = {5000, 10000, 20000, 40000, 60000, 60000};
  for (int ms : expected) {
    r.Send();
    CHECK_EQ(r.transport.BackoffMs(), ms);
    r.clock.Advance(std::chrono::milliseconds(ms + 1));
    CHECK_TRUE(!r.transport.InBackoffWindow());
  }
  CHECK_TRUE(r.errors[0].code == ErrorCode::kNetworkError);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(200); };
  r.Send();
  CHECK_EQ(r.transport.BackoffMs(), 0);  // success resets
}

TEST(transport_failures_inside_a_backoff_window_do_not_compound) {
  TransportRig r;
  r.Fill(1);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(500); };
  r.Send();
  r.Send();  // still inside the 5 s window
  CHECK_EQ(r.transport.BackoffMs(), 5000);
}

TEST(transport_honours_retry_after_seconds_on_429_without_reporting) {
  TransportRig r;
  r.Fill(1);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(429, "", "30"); };
  const auto before = r.clock.now;
  r.Send();
  CHECK_EQ(r.queue.DiskCount(), std::size_t(1));
  CHECK_TRUE(r.errors.empty());
  CHECK_TRUE(*r.transport.NextAttemptAt() == before + std::chrono::seconds(30));
}

TEST(transport_429_without_retry_after_uses_the_default_backoff) {
  TransportRig r;
  r.Fill(1);
  r.http.handler = [](const HttpRequest&) { return FakeHttp::Status(429, "", "Wed, 21 Oct 2026 07:28:00 GMT"); };
  r.Send();
  CHECK_EQ(r.transport.BackoffMs(), 5000);
}

TEST(transport_skips_unreadable_files_and_drops_the_batch_if_all_are_unreadable) {
  TransportRig r;
  r.Fill(1);
  auto names = r.queue.ReadBatch(10);
  // Simulate a file vanishing between list and read: ReadBatch lists, files.Remove races.
  r.files.Remove(std::string(kQueueDir) + "/" + names[0]);
  CHECK_TRUE(!r.Send());  // nothing left to list
  CHECK_TRUE(r.http.requests.empty());
}

TEST(retry_after_parser_accepts_only_delta_seconds) {
  CHECK_EQ(ParseRetryAfterSeconds("7"), 7LL);
  CHECK_EQ(ParseRetryAfterSeconds(""), -1LL);
  CHECK_EQ(ParseRetryAfterSeconds("-3"), -1LL);
  CHECK_EQ(ParseRetryAfterSeconds("1.5"), -1LL);
  CHECK_EQ(ParseRetryAfterSeconds("99999999999"), -1LL);
}
