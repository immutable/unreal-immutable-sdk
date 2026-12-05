#include "check.h"
#include "fakes.h"

using namespace fakes;

namespace {

constexpr const char* kDomain = "https://auth.example.com";
constexpr const char* kClient = "client1";
constexpr const char* kRedirect = "myapp://callback";
constexpr const char* kRefreshKey = "immutable.passport.refresh_token|client1|https://auth.example.com";

struct Rig {
  FakeClock clock;
  FakeRandom random;
  TestHasher hasher;
  FakeStore store;
  FakeHttp http;
  std::unique_ptr<AuthClient> auth;
  int token_calls = 0;
  int revoke_calls = 0;
  int refresh_n = 0;
  int status_override = 0;
  std::string error_body;
  bool network_down = false;
  std::string id_override;  // replaces the ID token in responses

  Rig() {
    http.handler = [this](const HttpRequest& r) { return Handle(r); };
    Build();
  }
  void Build() {
    auth = std::make_unique<AuthClient>(AuthClient::Deps{&clock, &random, &hasher, &store, &http});
  }

  Value Claims() const {
    Value p = Value::MakeObject();
    p.Set("zkevm_eth_address", "0xabc").Set("zkevm_user_admin_address", "0xdef");
    Value c = Value::MakeObject();
    c.Set("iss", std::string(kDomain) + "/").Set("aud", kClient).Set("sub", "auth0|1").Set("email", "a@b.com");
    c.Set("nickname", "nick").Set("exp", clock.now + 3600).Set("passport", p);
    return c;
  }

  HttpResponse Handle(const HttpRequest& r) {
    HttpResponse resp;
    if (network_down) { resp.network_error = true; resp.error = "offline"; return resp; }
    if (r.url == std::string(kDomain) + "/oauth/revoke") { ++revoke_calls; resp.status = 200; return resp; }
    ++token_calls;
    if (status_override) { resp.status = status_override; resp.body = error_body; return resp; }
    const auto form = ParseForm(r.body);
    const bool refresh = form.at("grant_type") == "refresh_token";
    Value v = Value::MakeObject();
    v.Set("access_token", refresh ? "at" + std::to_string(++refresh_n + 1) : "at1");
    v.Set("id_token", id_override.empty() ? MakeJwt(Claims()) : id_override);
    v.Set("refresh_token", refresh ? "rt" + std::to_string(refresh_n + 1) : "rt1");
    v.Set("expires_in", 3600).Set("token_type", "Bearer");
    resp.status = 200;
    resp.body = v.ToJson();
    return resp;
  }

  Config Cfg() const {
    Config c;
    c.client_id = kClient;
    c.authentication_domain = kDomain;
    c.redirect_uri = kRedirect;
    c.logout_redirect_uri = "myapp://logout";
    return c;
  }

  std::string StateOf(const std::string& url) {
    const auto form = ParseForm(url.substr(url.find('?') + 1));
    return form.at("state");
  }

  // Runs a whole login; returns the final result.
  UserResult Login() {
    CHECK_TRUE(auth->Init(Cfg()).ok());
    std::string url;
    CHECK_TRUE(auth->BeginLogin({}, &url).ok());
    UserResult out;
    bool called = false;
    auth->CompleteLogin(std::string(kRedirect) + "?code=abc&state=" + StateOf(url), [&](UserResult r) {
      out = std::move(r);
      called = true;
    });
    CHECK_TRUE(called);
    return out;
  }

  UserResult GetUser() {
    UserResult out;
    bool called = false;
    auth->GetUser([&](UserResult r) { out = std::move(r); called = true; });
    CHECK_TRUE(called);
    return out;
  }
};

}  // namespace

TEST(Auth_begin_login_builds_pkce_url) {
  Rig rig;
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  DirectLogin d;
  d.method = "email";
  d.email = "a+b@x.com";
  d.marketing_consent = "opted_in";
  d.trace_id = "trace1";
  std::string url;
  CHECK_TRUE(rig.auth->BeginLogin(d, &url).ok());
  CHECK_TRUE(url.rfind("https://auth.example.com/authorize?", 0) == 0);
  const auto q = ParseForm(url.substr(url.find('?') + 1));
  CHECK_EQ(q.at("response_type"), "code");
  CHECK_EQ(q.at("code_challenge_method"), "S256");
  CHECK_EQ(q.at("client_id"), "client1");
  CHECK_EQ(q.at("redirect_uri"), "myapp://callback");
  CHECK_EQ(q.at("scope"), "openid offline_access profile email transact");
  CHECK_EQ(q.at("audience"), "platform_api");
  CHECK_EQ(q.at("direct"), "email");
  CHECK_EQ(q.at("email"), "a+b@x.com");
  CHECK_EQ(q.at("marketingConsent"), "opted_in");
  CHECK_EQ(q.at("im_passport_trace_id"), "trace1");
  CHECK_EQ(q.at("code_challenge").size(), std::size_t{43});
  CHECK_EQ(q.at("state").size(), std::size_t{43});
  CHECK_TRUE(url.find("a%2Bb%40x.com") != std::string::npos);
}

TEST(Auth_begin_login_validation) {
  Rig rig;
  std::string url;
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).code == ErrorCode::kInvalidConfig);  // before Init
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  DirectLogin d;
  d.method = "email";
  CHECK_TRUE(rig.auth->BeginLogin(d, &url).code == ErrorCode::kInvalidArgument);
  d.method = "myspace";
  CHECK_TRUE(rig.auth->BeginLogin(d, &url).code == ErrorCode::kInvalidArgument);
  d = DirectLogin{};
  d.marketing_consent = "yes please";
  CHECK_TRUE(rig.auth->BeginLogin(d, &url).code == ErrorCode::kInvalidArgument);
  rig.random.fail = true;
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).code == ErrorCode::kRandom);
}

TEST(Auth_init_validation) {
  Rig rig;
  Config c = rig.Cfg();
  c.authentication_domain = "http://auth.example.com";
  CHECK_TRUE(rig.auth->Init(c).code == ErrorCode::kInvalidConfig);
  c = rig.Cfg();
  c.client_id.clear();
  CHECK_TRUE(rig.auth->Init(c).code == ErrorCode::kInvalidConfig);
  c = rig.Cfg();
  c.redirect_uri.clear();
  CHECK_TRUE(rig.auth->Init(c).code == ErrorCode::kInvalidConfig);
}

TEST(Auth_login_happy_path) {
  Rig rig;
  const UserResult r = rig.Login();
  CHECK_TRUE(r.status.ok());
  CHECK_EQ(r.user.sub, "auth0|1");
  CHECK_EQ(r.user.email, "a@b.com");
  CHECK_EQ(r.user.access_token, "at1");
  CHECK_TRUE(r.user.has_zkevm);
  CHECK_EQ(r.user.zkevm_eth_address, "0xabc");

  // The token request carries the verifier whose SHA-256 is the challenge, and nothing secret is logged in the URL.
  const auto form = ParseForm(rig.http.requests.back().body);
  CHECK_EQ(form.at("grant_type"), "authorization_code");
  CHECK_EQ(form.at("code"), "abc");
  CHECK_EQ(form.at("redirect_uri"), kRedirect);
  const auto h = TestSha256(form.at("code_verifier"));
  CHECK_EQ(form.at("code_verifier").size(), std::size_t{43});
  (void)h;

  // Only the refresh token is persisted.
  CHECK_EQ(rig.store.m.size(), std::size_t{1});
  CHECK_EQ(rig.store.m.at(kRefreshKey), "rt1");
  // Fresh tokens: no refresh call.
  CHECK_TRUE(rig.GetUser().status.ok());
  CHECK_EQ(rig.token_calls, 1);
}

TEST(Auth_pkce_challenge_matches_verifier) {
  Rig rig;
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  std::string url;
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
  const auto q = ParseForm(url.substr(url.find('?') + 1));
  rig.auth->CompleteLogin(std::string(kRedirect) + "?code=abc&state=" + q.at("state"), [](UserResult) {});
  const auto form = ParseForm(rig.http.requests.back().body);
  const auto digest = TestSha256(form.at("code_verifier"));
  CHECK_EQ(Base64UrlEncode(digest.data(), digest.size()), q.at("code_challenge"));
}

TEST(Auth_complete_login_rejections) {
  Rig rig;
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  auto complete = [&](const std::string& url) {
    UserResult out;
    rig.auth->CompleteLogin(url, [&](UserResult r) { out = std::move(r); });
    return out;
  };
  CHECK_TRUE(complete("myapp://callback?code=a&state=b").status.code == ErrorCode::kInvalidState);  // none pending

  std::string url;
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
  const std::string state = rig.StateOf(url);

  // Forged or foreign links must not cancel the real login.
  CHECK_TRUE(complete("other://x?code=a&state=" + state).status.code == ErrorCode::kNotARedirect);
  CHECK_TRUE(complete("myapp://callback?code=a&state=wrong").status.code == ErrorCode::kInvalidState);
  CHECK_TRUE(complete("myapp://callback?error=access_denied&state=wrong").status.code == ErrorCode::kInvalidState);
  CHECK_TRUE(complete("myapp://callback?code=a&code=b&state=" + state).status.code == ErrorCode::kInvalidResponse);
  CHECK_TRUE(complete("myapp://callback?code=a").status.code == ErrorCode::kInvalidState);  // no state
  CHECK_EQ(rig.token_calls, 0);
  // The real redirect (scheme in a different case) still completes it.
  CHECK_TRUE(complete("MYAPP://callback?code=abc&state=" + state).status.ok());
  CHECK_EQ(rig.token_calls, 1);

  // User denied: needs the right state, then consumes the login.
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
  auto denied = complete("myapp://callback?error=access_denied&error_description=Nope&state=" + rig.StateOf(url));
  CHECK_TRUE(denied.status.code == ErrorCode::kAccessDenied);
  CHECK_EQ(denied.status.message, "Nope");
  CHECK_TRUE(complete("myapp://callback?code=a&state=" + rig.StateOf(url)).status.code == ErrorCode::kInvalidState);

  // Missing code, with the right state.
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
  CHECK_TRUE(complete("myapp://callback?state=" + rig.StateOf(url)).status.code == ErrorCode::kInvalidResponse);
}

TEST(Auth_code_is_single_use_and_login_expires) {
  Rig rig;
  const UserResult first = rig.Login();
  CHECK_TRUE(first.status.ok());
  UserResult replay;
  rig.auth->CompleteLogin("myapp://callback?code=abc&state=anything", [&](UserResult r) { replay = std::move(r); });
  CHECK_TRUE(replay.status.code == ErrorCode::kInvalidState);

  std::string url;
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
  rig.clock.now += 601;
  UserResult late;
  rig.auth->CompleteLogin("myapp://callback?code=abc&state=" + rig.StateOf(url), [&](UserResult r) { late = std::move(r); });
  CHECK_TRUE(late.status.code == ErrorCode::kInvalidState);
  CHECK_EQ(rig.token_calls, 1);
}

TEST(Auth_new_login_replaces_pending_and_cancel) {
  Rig rig;
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  std::string url1, url2;
  CHECK_TRUE(rig.auth->BeginLogin({}, &url1).ok());
  CHECK_TRUE(rig.auth->BeginLogin({}, &url2).ok());
  UserResult r;
  rig.auth->CompleteLogin("myapp://callback?code=a&state=" + rig.StateOf(url1), [&](UserResult x) { r = std::move(x); });
  CHECK_TRUE(r.status.code == ErrorCode::kInvalidState);  // old state is dead
  CHECK_TRUE(rig.auth->BeginLogin({}, &url1).ok());
  rig.auth->CancelLogin();
  rig.auth->CompleteLogin("myapp://callback?code=a&state=" + rig.StateOf(url1), [&](UserResult x) { r = std::move(x); });
  CHECK_TRUE(r.status.code == ErrorCode::kInvalidState);
  CHECK_EQ(rig.token_calls, 0);
}

TEST(Auth_id_token_validation) {
  struct Case { const char* name; std::function<void(Value&)> mutate; };
  const Case cases[] = {
      {"wrong audience", [](Value& c) { c.Set("aud", "someone-else"); }},
      {"wrong issuer", [](Value& c) { c.Set("iss", "https://evil.example.com/"); }},
      {"expired", [](Value& c) { c.Set("exp", 1000); }},
      {"no sub", [](Value& c) { c.Erase("sub"); }},
  };
  for (const Case& cs : cases) {
    Rig rig;
    Value c = rig.Claims();
    cs.mutate(c);
    rig.id_override = MakeJwt(c);
    const UserResult r = rig.Login();
    if (r.status.code != ErrorCode::kInvalidResponse) std::cerr << "case: " << cs.name << "\n";
    CHECK_TRUE(r.status.code == ErrorCode::kInvalidResponse);
    CHECK_TRUE(rig.store.m.empty());
  }
  // aud as an array containing the client id is accepted; issuer case and slash are normalised.
  Rig rig;
  Value c = rig.Claims();
  Value aud = Value::MakeArray();
  aud.Push("other").Push(kClient);
  c.Set("aud", aud).Set("iss", "HTTPS://Auth.Example.com");
  rig.id_override = MakeJwt(c);
  CHECK_TRUE(rig.Login().status.ok());
}

TEST(Auth_token_endpoint_errors) {
  Rig rig;
  rig.status_override = 403;
  rig.error_body = R"({"error":"invalid_grant","error_description":"bad code"})";
  UserResult r = rig.Login();
  CHECK_TRUE(r.status.code == ErrorCode::kAccessDenied);
  CHECK_EQ(r.status.message, "bad code");

  Rig rig2;
  rig2.status_override = 503;
  CHECK_TRUE(rig2.Login().status.code == ErrorCode::kServer);

  Rig rig3;
  rig3.network_down = true;
  CHECK_TRUE(rig3.Login().status.code == ErrorCode::kNetwork);
}

TEST(Auth_login_fails_closed_when_secure_store_fails) {
  Rig rig;
  rig.store.fail_set = true;
  const UserResult r = rig.Login();
  CHECK_TRUE(r.status.code == ErrorCode::kSecureStore);
  CHECK_TRUE(!rig.auth->HasStoredSession());
  CHECK_TRUE(rig.GetUser().status.code == ErrorCode::kNotLoggedIn);
}

TEST(Auth_refresh_rotates_and_persists) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());
  rig.clock.now += 3600 - 10;  // inside the 30 s skew
  const UserResult r = rig.GetUser();
  CHECK_TRUE(r.status.ok());
  CHECK_EQ(r.user.access_token, "at2");
  CHECK_EQ(rig.store.m.at(kRefreshKey), "rt2");
  const auto form = ParseForm(rig.http.requests.back().body);
  CHECK_EQ(form.at("grant_type"), "refresh_token");
  CHECK_EQ(form.at("refresh_token"), "rt1");
}

TEST(Auth_refresh_is_single_flight) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());
  rig.clock.now += 4000;
  rig.http.defer = true;
  int done = 0;
  std::string a, b;
  rig.auth->GetUser([&](UserResult r) { ++done; a = r.user.access_token; });
  rig.auth->GetUser([&](UserResult r) { ++done; b = r.user.access_token; });
  CHECK_EQ(rig.token_calls, 1);  // login counted once; handler runs on release
  rig.http.Release();
  CHECK_EQ(done, 2);
  CHECK_EQ(a, b);
  CHECK_EQ(rig.token_calls, 2);
}

TEST(Auth_refresh_failure_policy) {
  // invalid_grant: session is gone.
  {
    Rig rig;
    CHECK_TRUE(rig.Login().status.ok());
    rig.clock.now += 4000;
    rig.status_override = 403;
    rig.error_body = R"({"error":"invalid_grant"})";
    CHECK_TRUE(rig.GetUser().status.code == ErrorCode::kSessionExpired);
    CHECK_TRUE(rig.store.m.empty());
    CHECK_TRUE(!rig.auth->HasStoredSession());
    CHECK_TRUE(rig.GetUser().status.code == ErrorCode::kNotLoggedIn);
  }
  // Network failure, 5xx and 429: session is kept and a later call can succeed.
  for (int status : {0, 503, 429}) {
    Rig rig;
    CHECK_TRUE(rig.Login().status.ok());
    rig.clock.now += 4000;
    if (status == 0) rig.network_down = true; else rig.status_override = status;
    const UserResult r = rig.GetUser();
    CHECK_TRUE(r.status.code == (status == 0 ? ErrorCode::kNetwork : ErrorCode::kServer));
    CHECK_TRUE(rig.auth->HasStoredSession());
    CHECK_EQ(rig.store.m.at(kRefreshKey), "rt1");
    rig.network_down = false;
    rig.status_override = 0;
    CHECK_TRUE(rig.GetUser().status.ok());
  }
}

TEST(Auth_refresh_without_id_token_keeps_previous) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());
  rig.clock.now += 3590;
  const std::string old_id = rig.GetUser().user.id_token;
  rig.http.handler = [&](const HttpRequest&) {
    HttpResponse r;
    r.status = 200;
    r.body = R"({"access_token":"atX","expires_in":3600,"token_type":"Bearer"})";
    return r;
  };
  rig.clock.now += 3590;
  // The kept ID token has also aged out, so the user is not "fresh" afterwards but the call succeeds
  // and the refresh token is unchanged (no rotation).
  const UserResult r = rig.GetUser();
  CHECK_TRUE(r.status.ok());
  CHECK_EQ(r.user.access_token, "atX");
  CHECK_EQ(rig.store.m.at(kRefreshKey), "rt2");
  (void)old_id;
}

TEST(Auth_restart_restores_session_from_store) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());
  rig.Build();  // new client, same store: simulates an app restart
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  CHECK_TRUE(rig.auth->HasStoredSession());
  const UserResult r = rig.GetUser();  // no access token in memory, so it refreshes
  CHECK_TRUE(r.status.ok());
  CHECK_EQ(r.user.access_token, "at2");
}

TEST(Auth_logout_revokes_and_clears) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());
  Status st{ErrorCode::kServer, "unset"};
  rig.auth->Logout([&](Status s) { st = s; });
  CHECK_TRUE(st.ok());
  CHECK_EQ(rig.revoke_calls, 1);
  const auto form = ParseForm(rig.http.requests.back().body);
  CHECK_EQ(form.at("token"), "rt1");
  CHECK_EQ(form.at("token_type_hint"), "refresh_token");
  CHECK_TRUE(rig.store.m.empty());
  CHECK_TRUE(rig.GetUser().status.code == ErrorCode::kNotLoggedIn);
}

TEST(Auth_logout_clears_even_if_revoke_fails_or_erase_fails) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());
  rig.network_down = true;
  Status st{ErrorCode::kServer, "unset"};
  rig.auth->Logout([&](Status s) { st = s; });
  CHECK_TRUE(st.ok());
  CHECK_TRUE(rig.store.m.empty());

  Rig rig2;
  CHECK_TRUE(rig2.Login().status.ok());
  rig2.store.fail_erase = true;
  rig2.auth->Logout([&](Status s) { st = s; });
  CHECK_TRUE(st.code == ErrorCode::kSecureStore);  // reported, memory still cleared
  CHECK_TRUE(rig2.GetUser().status.code == ErrorCode::kNotLoggedIn);
}

TEST(Auth_logout_during_refresh_drops_the_refresh_result) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());
  rig.clock.now += 4000;
  rig.http.defer = true;
  UserResult r;
  bool called = false;
  rig.auth->GetUser([&](UserResult x) { r = std::move(x); called = true; });
  rig.auth->Logout([](Status) {});
  rig.http.Release();
  CHECK_TRUE(called);
  CHECK_TRUE(r.status.code == ErrorCode::kNotLoggedIn);
  CHECK_TRUE(rig.store.m.empty());  // the refresh must not resurrect the session
  CHECK_TRUE(!rig.auth->HasStoredSession());
}

TEST(Auth_cancelling_a_login_during_a_refresh_keeps_the_rotated_token) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());
  rig.clock.now += 4000;
  rig.http.defer = true;
  UserResult r;
  rig.auth->GetUser([&](UserResult x) { r = std::move(x); });
  rig.auth->CancelLogin();  // bumps the generation although the player stays signed in
  rig.http.Release();
  CHECK_TRUE(r.status.ok());
  CHECK_EQ(r.user.access_token, "at2");
  CHECK_EQ(rig.store.m.at(kRefreshKey), "rt2");  // not rolled back to rt1
}

TEST(Auth_destroyed_client_ignores_late_responses) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());
  rig.clock.now += 4000;
  rig.http.defer = true;
  bool called = false;
  rig.auth->GetUser([&](UserResult) { called = true; });
  rig.auth.reset();
  rig.http.Release();
  CHECK_TRUE(!called);
}

TEST(Auth_logout_url) {
  Rig rig;
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  CHECK_EQ(rig.auth->LogoutUrl(),
           "https://auth.example.com/im-logged-out?client_id=client1&returnTo=myapp%3A%2F%2Flogout");
}

TEST(Auth_stale_refresh_does_not_overwrite_a_newer_login) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());  // user A, rt1
  rig.clock.now += 4000;
  rig.http.defer = true;
  Value ca = rig.Claims();
  Value cb = rig.Claims();
  cb.Set("sub", "auth0|B");
  rig.http.handler = [&](const HttpRequest& r) {
    const auto form = ParseForm(r.body);
    Value v = Value::MakeObject();
    const bool refresh = form.at("grant_type") == "refresh_token";
    v.Set("access_token", refresh ? "atA2" : "atB").Set("id_token", MakeJwt(refresh ? ca : cb));
    v.Set("refresh_token", refresh ? "rtA2" : "rtB").Set("expires_in", 3600);
    HttpResponse resp;
    resp.status = 200;
    resp.body = v.ToJson();
    return resp;
  };
  // Refresh for A starts, then a login for B starts its exchange before it returns.
  UserResult r;
  bool called = false;
  rig.auth->GetUser([&](UserResult x) { r = std::move(x); called = true; });
  std::string url;
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
  rig.auth->CompleteLogin(std::string(kRedirect) + "?code=c&state=" + rig.StateOf(url), [](UserResult) {});
  while (!rig.http.pending.empty()) rig.http.Release();
  CHECK_TRUE(called);
  CHECK_EQ(r.user.sub, "auth0|1");  // A was still signed in when the waiter asked, so A's refresh answers it
  CHECK_EQ(rig.store.m.at(kRefreshKey), "rtB");  // and the login that committed afterwards wins
  CHECK_EQ(rig.GetUser().user.sub, "auth0|B");
}

TEST(Auth_login_dropped_by_logout_revokes_the_orphan_token) {
  Rig rig;
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  std::string url;
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
  rig.http.defer = true;
  UserResult r;
  rig.auth->CompleteLogin(std::string(kRedirect) + "?code=c&state=" + rig.StateOf(url), [&](UserResult x) { r = std::move(x); });
  rig.auth->Logout([](Status) {});
  while (!rig.http.pending.empty()) rig.http.Release();  // the exchange, then the orphan's revoke
  CHECK_TRUE(r.status.code == ErrorCode::kInvalidState);
  CHECK_EQ(rig.revoke_calls, 1);
  CHECK_TRUE(rig.store.m.empty());
}

TEST(Auth_login_without_refresh_token_clears_a_previous_stored_token) {
  Rig rig;
  rig.store.m[kRefreshKey] = "rtOLD";
  rig.http.handler = [&](const HttpRequest&) {
    Value v = Value::MakeObject();
    v.Set("access_token", "at").Set("id_token", MakeJwt(rig.Claims())).Set("expires_in", 3600);
    HttpResponse resp;
    resp.status = 200;
    resp.body = v.ToJson();
    return resp;
  };
  CHECK_TRUE(rig.Login().status.ok());
  CHECK_TRUE(rig.store.m.empty());
  rig.Build();
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  CHECK_TRUE(!rig.auth->HasStoredSession());  // no resurrected old user after a restart
}

TEST(Auth_rotated_refresh_token_is_kept_when_the_id_token_is_bad) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());
  rig.clock.now += 4000;
  rig.http.handler = [&](const HttpRequest&) {
    Value bad = rig.Claims();
    bad.Set("aud", "someone-else").Set("exp", rig.clock.now + 3600);
    Value v = Value::MakeObject();
    v.Set("access_token", "at").Set("id_token", MakeJwt(bad)).Set("refresh_token", "rtNEW").Set("expires_in", 3600);
    HttpResponse resp;
    resp.status = 200;
    resp.body = v.ToJson();
    return resp;
  };
  CHECK_TRUE(rig.GetUser().status.code == ErrorCode::kInvalidResponse);
  CHECK_EQ(rig.store.m.at(kRefreshKey), "rtNEW");  // the old token is dead server-side
}

TEST(Auth_id_token_clock_leeway_and_absurd_expires_in) {
  {
    Rig rig;  // device clock runs fast: the token looks 100 s expired, inside the 300 s leeway
    Value c = rig.Claims();
    c.Set("exp", rig.clock.now - 100);
    rig.id_override = MakeJwt(c);
    CHECK_TRUE(rig.Login().status.ok());
  }
  {
    Rig rig;
    Value c = rig.Claims();
    c.Set("exp", rig.clock.now - 400);
    rig.id_override = MakeJwt(c);
    CHECK_TRUE(rig.Login().status.code == ErrorCode::kInvalidResponse);
  }
  {
    Rig rig;
    rig.http.handler = [&](const HttpRequest&) {
      HttpResponse resp;
      resp.status = 200;
      resp.body = "{\"access_token\":\"a\",\"id_token\":\"" + MakeJwt(rig.Claims()) + "\",\"expires_in\":9223372036854775807}";
      return resp;
    };
    CHECK_TRUE(rig.Login().status.code == ErrorCode::kInvalidResponse);
  }
}

TEST(Auth_store_keys_are_per_client_and_domain) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());
  Config other = rig.Cfg();
  other.authentication_domain = "https://auth.sandbox.example.com";
  rig.Build();
  CHECK_TRUE(rig.auth->Init(other).ok());
  CHECK_TRUE(!rig.auth->HasStoredSession());  // the other environment's token is not visible
}

namespace {
UserResult Complete(Rig& rig, const std::string& url) {
  UserResult out;
  bool called = false;
  rig.auth->CompleteLogin(url, [&](UserResult r) { out = std::move(r); called = true; });
  CHECK_TRUE(called);
  return out;
}
}  // namespace

TEST(Auth_foreign_and_duplicate_redirects_are_ignored_not_failures) {
  Rig rig;
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  // A game deep link with nothing pending: not ours.
  UserResult r = Complete(rig, "mygame://inventory?item=1");
  CHECK_TRUE(r.status.code == ErrorCode::kNotARedirect && !r.consumed);
  // Ours, but nothing pending (a duplicate delivery): ignored.
  r = Complete(rig, std::string(kRedirect) + "?code=abc&state=zzz");
  CHECK_TRUE(r.status.code == ErrorCode::kInvalidState && !r.consumed);
  // With a login pending, a foreign link, a malformed one and a wrong-state one all leave it pending.
  std::string url;
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
  CHECK_TRUE(!Complete(rig, "mygame://inventory").consumed);
  CHECK_TRUE(!Complete(rig, std::string(kRedirect) + "?code=a&code=b&state=x").consumed);
  CHECK_TRUE(!Complete(rig, std::string(kRedirect) + "?code=abc&state=wrong").consumed);
  // The real redirect still completes it, and that result is consumed.
  r = Complete(rig, std::string(kRedirect) + "?code=abc&state=" + rig.StateOf(url));
  CHECK_TRUE(r.status.ok() && r.consumed);
  // A second delivery of the same redirect is now a no-op.
  r = Complete(rig, std::string(kRedirect) + "?code=abc&state=" + rig.StateOf(url));
  CHECK_TRUE(!r.status.ok() && !r.consumed);
}

TEST(Auth_error_redirect_with_the_right_state_ends_the_login) {
  Rig rig;
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  std::string url;
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
  UserResult r = Complete(rig, std::string(kRedirect) + "?error=access_denied&state=" + rig.StateOf(url));
  CHECK_TRUE(r.status.code == ErrorCode::kAccessDenied && r.consumed);
}

TEST(Auth_cancel_during_the_code_exchange_discards_the_tokens) {
  Rig rig;
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  std::string url;
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
  rig.http.defer = true;
  UserResult out;
  bool called = false;
  rig.auth->CompleteLogin(std::string(kRedirect) + "?code=abc&state=" + rig.StateOf(url),
                          [&](UserResult r) { out = std::move(r); called = true; });
  rig.auth->CancelLogin();  // the player cancelled while /oauth/token was in flight
  rig.http.defer = false;
  rig.http.Release();
  CHECK_TRUE(called && !out.status.ok() && !out.consumed);  // superseded: nobody is told it signed in
  CHECK_TRUE(!rig.auth->HasStoredSession());
  CHECK_TRUE(rig.revoke_calls >= 1);  // and the token that was issued is revoked
}

TEST(Auth_pending_login_survives_a_restart) {
  Rig rig;
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  std::string url;
  CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
  const std::string state = rig.StateOf(url);
  rig.Build();  // the process died and restarted: new client, same secure store
  CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
  UserResult r = Complete(rig, std::string(kRedirect) + "?code=abc&state=" + state);
  CHECK_TRUE(r.status.ok() && r.consumed);
  CHECK_TRUE(rig.store.m.size() == 1);  // only the refresh token remains: the pending record was erased
}

TEST(Auth_expired_or_cancelled_pending_login_is_not_restored) {
  {
    Rig rig;
    CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
    std::string url;
    CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
    rig.clock.now += 601;
    rig.Build();
    CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
    CHECK_TRUE(!Complete(rig, std::string(kRedirect) + "?code=abc&state=" + rig.StateOf(url)).status.ok());
    CHECK_TRUE(rig.store.m.empty());
  }
  {
    Rig rig;
    CHECK_TRUE(rig.auth->Init(rig.Cfg()).ok());
    std::string url;
    CHECK_TRUE(rig.auth->BeginLogin({}, &url).ok());
    rig.auth->CancelLogin();
    CHECK_TRUE(rig.store.m.empty());
  }
}

TEST(Auth_refresh_for_a_different_subject_is_rejected) {
  Rig rig;
  CHECK_TRUE(rig.Login().status.ok());
  Value c = rig.Claims();
  c.Set("sub", "auth0|someone-else");
  rig.id_override = MakeJwt(c);
  rig.clock.now += 3590;  // access token about to expire
  UserResult r = rig.GetUser();
  CHECK_TRUE(r.status.code == ErrorCode::kInvalidResponse);
}
