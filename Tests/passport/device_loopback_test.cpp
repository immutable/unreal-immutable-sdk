// Device authorization grant (RFC 8628) and the loopback request parser.
#include "check.h"
#include "fakes.h"

using namespace fakes;

namespace {

constexpr const char* kDomain = "https://auth.example.com";

struct FakeScheduler : IScheduler {
  std::vector<std::pair<double, std::function<void()>>> queue;
  void After(double s, std::function<void()> fn) override { queue.push_back({s, std::move(fn)}); }
  // Runs the oldest scheduled callback and returns the delay it asked for (-1 if none).
  double RunNext(FakeClock* clock = nullptr) {
    if (queue.empty()) return -1;
    auto [delay, fn] = std::move(queue.front());
    queue.erase(queue.begin());
    if (clock) clock->now += static_cast<std::int64_t>(delay);
    fn();
    return delay;
  }
};

struct Rig {
  FakeClock clock;
  FakeRandom random;
  TestHasher hasher;
  FakeStore store;
  FakeHttp http;
  FakeScheduler sched;
  std::unique_ptr<AuthClient> auth;
  std::vector<std::string> poll_errors;  // popped one per token poll; empty means approved
  int device_requests = 0, token_polls = 0;
  std::string device_body = R"({"device_code":"dc1","user_code":"ABCD-EFGH","verification_uri":"https://auth.example.com/activate","expires_in":900,"interval":5})";

  Rig() {
    http.handler = [this](const HttpRequest& r) { return Handle(r); };
    auth = std::make_unique<AuthClient>(AuthClient::Deps{&clock, &random, &hasher, &store, &http, &sched});
    Config c;
    c.client_id = "client1";
    c.authentication_domain = kDomain;
    c.redirect_uri = "myapp://callback";
    CHECK_TRUE(auth->Init(c).ok());
  }

  HttpResponse Handle(const HttpRequest& r) {
    HttpResponse resp;
    resp.status = 200;
    if (r.url == std::string(kDomain) + "/oauth/device/code") {
      ++device_requests;
      resp.body = device_body;
      return resp;
    }
    if (r.url == std::string(kDomain) + "/oauth/revoke") return resp;
    ++token_polls;
    CHECK_EQ(ParseForm(r.body).at("grant_type"), "urn:ietf:params:oauth:grant-type:device_code");
    CHECK_EQ(ParseForm(r.body).at("device_code"), "dc1");
    if (!poll_errors.empty()) {
      const std::string e = poll_errors.front();
      poll_errors.erase(poll_errors.begin());
      if (e == "network") { resp.status = 0; resp.network_error = true; resp.error = "offline"; return resp; }
      resp.status = e == "access_denied" || e == "expired_token" ? 403 : 400;
      resp.body = "{\"error\":\"" + e + "\"}";
      return resp;
    }
    Value c = Value::MakeObject();
    c.Set("iss", std::string(kDomain) + "/").Set("aud", "client1").Set("sub", "auth0|1").Set("exp", clock.now + 3600);
    Value v = Value::MakeObject();
    v.Set("access_token", "at1").Set("id_token", MakeJwt(c)).Set("refresh_token", "rt1").Set("expires_in", 3600);
    resp.body = v.ToJson();
    return resp;
  }

  struct Outcome {
    bool started = false, finished = false;
    Status start_status;
    DeviceCode code;
    UserResult result;
  };
  std::shared_ptr<Outcome> Begin() {
    auto o = std::make_shared<Outcome>();
    auth->BeginDeviceLogin(
        [o](Status s, DeviceCode c) { o->started = true; o->start_status = s; o->code = c; },
        [o](UserResult r) { o->finished = true; o->result = std::move(r); });
    return o;
  }
};

}  // namespace

TEST(Device_login_polls_until_approved) {
  Rig rig;
  rig.poll_errors = {"authorization_pending", "network", "authorization_pending"};
  auto o = rig.Begin();
  CHECK_TRUE(o->started && o->start_status.ok());
  CHECK_EQ(o->code.user_code, "ABCD-EFGH");
  CHECK_EQ(o->code.expires_in, std::int64_t{600});  // capped at login_timeout_seconds
  CHECK_EQ(rig.sched.queue.front().first, 5.0);
  for (int i = 0; i < 3; ++i) {
    CHECK_TRUE(!o->finished);
    rig.sched.RunNext(&rig.clock);
  }
  CHECK_TRUE(!o->finished);
  rig.sched.RunNext(&rig.clock);  // the fourth poll is approved
  CHECK_TRUE(o->finished && o->result.status.ok());
  CHECK_EQ(o->result.user.sub, "auth0|1");
  CHECK_TRUE(rig.auth->HasStoredSession());
  CHECK_TRUE(rig.sched.queue.empty());  // polling stopped
}

TEST(Device_login_slow_down_adds_five_seconds) {
  Rig rig;
  rig.poll_errors = {"slow_down"};
  auto o = rig.Begin();
  rig.sched.RunNext(&rig.clock);
  CHECK_EQ(rig.sched.queue.front().first, 10.0);
}

TEST(Device_login_denied_and_expired_end_the_login) {
  for (const char* err : {"access_denied", "expired_token"}) {
    Rig rig;
    rig.poll_errors = {err};
    auto o = rig.Begin();
    rig.sched.RunNext(&rig.clock);
    CHECK_TRUE(o->finished && !o->result.status.ok());
    CHECK_TRUE(rig.sched.queue.empty());
    CHECK_TRUE(!rig.auth->HasStoredSession());
  }
}

TEST(Device_login_expires_by_the_clock) {
  Rig rig;
  rig.poll_errors = std::vector<std::string>(500, "authorization_pending");
  auto o = rig.Begin();
  rig.clock.now += 601;  // past the 600 s login timeout
  rig.sched.RunNext();
  CHECK_TRUE(o->finished && o->result.status.code == ErrorCode::kInvalidState);
}

TEST(Device_login_cancel_stops_polling) {
  Rig rig;
  rig.poll_errors = {"authorization_pending"};
  auto o = rig.Begin();
  rig.auth->CancelLogin();
  rig.sched.RunNext(&rig.clock);
  CHECK_EQ(rig.token_polls, 0);
  CHECK_TRUE(!o->finished);
}

TEST(Device_login_new_login_supersedes_the_old_one) {
  Rig rig;
  rig.poll_errors = {"authorization_pending"};
  auto first = rig.Begin();
  auto second = rig.Begin();
  rig.sched.RunNext(&rig.clock);  // first's poll: abandoned
  CHECK_EQ(rig.token_polls, 0);
  rig.sched.RunNext(&rig.clock);  // second's poll: pending
  CHECK_EQ(rig.token_polls, 1);
  CHECK_TRUE(!first->finished && !second->finished);
}

TEST(Device_login_rejects_bad_responses) {
  for (const char* body : {
           R"({"device_code":"dc1","user_code":"X","verification_uri":"http://auth.example.com/a","expires_in":900})",
           R"({"user_code":"X","verification_uri":"https://auth.example.com/a","expires_in":900})",
           R"({"device_code":"dc1","user_code":"X","verification_uri":"https://auth.example.com/a","verification_uri_complete":"javascript:1","expires_in":900})",
           R"({"device_code":"dc1","user_code":"X","verification_uri":"https://auth.example.com/a","expires_in":0})",
           "not json"}) {
    Rig rig;
    rig.device_body = body;
    auto o = rig.Begin();
    CHECK_TRUE(o->started && !o->start_status.ok());
    CHECK_TRUE(rig.sched.queue.empty());
    CHECK_TRUE(!o->finished);
  }
}

TEST(Device_login_needs_a_scheduler) {
  Rig rig;
  AuthClient bare(AuthClient::Deps{&rig.clock, &rig.random, &rig.hasher, &rig.store, &rig.http});
  Config c;
  c.client_id = "client1";
  c.authentication_domain = kDomain;
  c.redirect_uri = "myapp://callback";
  CHECK_TRUE(bare.Init(c).ok());
  Status s;
  bare.BeginDeviceLogin([&](Status st, DeviceCode) { s = st; }, [](UserResult) {});
  CHECK_TRUE(s.code == ErrorCode::kInvalidConfig);
}

TEST(Device_login_destroyed_client_silences_polls) {
  Rig rig;
  rig.poll_errors = {"authorization_pending"};
  auto o = rig.Begin();
  rig.auth.reset();
  rig.sched.RunNext(&rig.clock);  // must not touch the dead client
  CHECK_TRUE(!o->finished);
}

TEST(Loopback_parser_accepts_only_a_clean_get_with_the_right_host) {
  const std::vector<std::string> hosts = {"127.0.0.1:8080", "localhost:8080"};
  std::string t;
  const std::string good = "GET /callback?code=a&state=b HTTP/1.1\r\nHost: 127.0.0.1:8080\r\nAccept: */*\r\n\r\n";
  CHECK_TRUE(ParseLoopbackRequest(good, hosts, &t) == LoopbackParse::kOk);
  CHECK_EQ(t, "/callback?code=a&state=b");
  CHECK_TRUE(ParseLoopbackRequest("GET /c HTTP/1.1\r\nhOsT:  LocalHost:8080 \r\n\r\n", hosts, &t) == LoopbackParse::kOk);
  // Incomplete until the blank line.
  CHECK_TRUE(ParseLoopbackRequest("GET /c HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n", hosts, &t) == LoopbackParse::kNeedMore);
  CHECK_TRUE(ParseLoopbackRequest("", hosts, &t) == LoopbackParse::kNeedMore);
  const char* bad[] = {
      "POST /c HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n\r\n",               // not GET
      "GET /c HTTP/1.1\r\nHost: evil.example:8080\r\n\r\n",             // DNS rebinding
      "GET /c HTTP/1.1\r\n\r\n",                                        // no Host
      "GET /c HTTP/1.1\r\nHost: 127.0.0.1:8080\r\nHost: 127.0.0.1:8080\r\n\r\n",  // repeated Host
      "GET /c HTTP/2\r\nHost: 127.0.0.1:8080\r\n\r\n",                  // version
      "GET http://x/c HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n\r\n",        // absolute-form target
      "GET /a b HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n\r\n",              // space in target
      "GET / HTTP/1.1\nHost: 127.0.0.1:8080\n\n",                       // bare LF never completes: see below
  };
  for (int i = 0; i < 7; ++i) CHECK_TRUE(ParseLoopbackRequest(bad[i], hosts, &t) == LoopbackParse::kReject);
  CHECK_TRUE(ParseLoopbackRequest(bad[7], hosts, &t) == LoopbackParse::kNeedMore);
  // Oversized header block is rejected, with or without a terminator.
  CHECK_TRUE(ParseLoopbackRequest(std::string(9000, 'a'), hosts, &t) == LoopbackParse::kReject);
  CHECK_TRUE(ParseLoopbackRequest("GET /c HTTP/1.1\r\nX: " + std::string(9000, 'a') + "\r\n\r\n", hosts, &t) ==
             LoopbackParse::kReject);
}

TEST(Loopback_redirect_uri_parsing) {
  int port = 0;
  std::string path;
  CHECK_TRUE(ParseLoopbackRedirect("http://127.0.0.1:8080/callback", &port, &path));
  CHECK_EQ(port, 8080);
  CHECK_EQ(path, "/callback");
  CHECK_TRUE(ParseLoopbackRedirect("http://127.0.0.1:65535/a/b", &port, &path));
  CHECK_EQ(port, 65535);
  CHECK_TRUE(!ParseLoopbackRedirect("http://localhost:8080/callback", &port, &path));
  for (const char* bad : {"https://127.0.0.1:8080/c", "http://127.0.0.1/c", "http://127.0.0.1:0/c", "http://127.0.0.1:65536/c",
                          "http://127.0.0.1:8080", "http://127.0.0.1:8080c", "http://127.0.0.1:8080/c?x=1",
                          "http://127.0.0.1:8080/c#f", "http://evil.example:8080/c", "http://127.0.0.1:123456/c",
                          "http://127.0.0.1:/c", "myapp://callback"}) {
    CHECK_TRUE(!ParseLoopbackRedirect(bad, &port, &path));
  }
}

TEST(Custom_scheme_redirect_and_command_line_lookup) {
  std::string scheme;
  CHECK_TRUE(ParseCustomSchemeRedirect("MyGame://callback", &scheme));
  CHECK_EQ(scheme, "mygame");
  for (const char* bad : {"https://x/c", "HTTP://x/c", "http://127.0.0.1:8080/c", "mygame:/callback", "mygame://", "://x",
                          "1game://x", "my game://x", "my_game://x"}) {
    CHECK_TRUE(!ParseCustomSchemeRedirect(bad, &scheme));
  }
  const std::string expected = "mygame://callback";
  CHECK_EQ(FindRedirectInArgs({"Game.exe", "-log", "mygame://callback?code=a&state=b"}, expected), "mygame://callback?code=a&state=b");
  CHECK_EQ(FindRedirectInArgs({"Game.exe", "MYGAME://callback/?code=a"}, expected), "MYGAME://callback/?code=a");
  CHECK_EQ(FindRedirectInArgs({"Game.exe", "mygame://callbackx?code=a", "mygame://other"}, expected), "");
  CHECK_EQ(FindRedirectInArgs({}, expected), "");
}

TEST(Device_login_network_errors_slow_polling_and_long_server_intervals_are_honoured) {
  {
    Rig rig;
    rig.poll_errors = {"network"};
    auto o = rig.Begin();
    rig.sched.RunNext(&rig.clock);
    CHECK_EQ(rig.sched.queue.front().first, 10.0);  // RFC 8628 section 3.5: slower after a timeout
  }
  {
    Rig rig;
    rig.device_body = R"({"device_code":"dc1","user_code":"X","verification_uri":"https://auth.example.com/a","expires_in":900,"interval":120})";
    auto o = rig.Begin();
    CHECK_EQ(rig.sched.queue.front().first, 120.0);  // no 60 s clamp
  }
}
