#include "ImmutableAuthCore/Auth.h"

#include <algorithm>

#include "ImmutableAuthCore/Crypto.h"
#include "ImmutableAuthCore/Jwt.h"
#include "ImmutableAuthCore/Url.h"
#include "ImmutableAuthCore/Value.h"

namespace imtbl::passport {
namespace {

const std::string* Str(const Value& v, const char* key) {
  const Value* f = v.Find(key);
  return f ? f->AsString() : nullptr;
}

std::string StrOr(const Value& v, const char* key) {
  const std::string* s = Str(v, key);
  return s ? *s : std::string();
}

std::string Normalize(std::string s) {
  while (!s.empty() && s.back() == '/') s.pop_back();
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

Status Fail(ErrorCode code, std::string message) { return Status{code, std::move(message)}; }

UserResult ErrResult(Status s) {
  UserResult r;
  r.status = std::move(s);
  return r;
}

bool OneOf(const std::string& v, std::initializer_list<const char*> allowed) {
  for (const char* a : allowed) if (v == a) return true;
  return false;
}

constexpr std::int64_t kMaxExpiresInSeconds = 10LL * 365 * 24 * 3600;  // rejects absurd values, avoids overflow

struct Tokens {
  std::string access, id, refresh;
  std::int64_t access_exp = 0, id_exp = 0;
  Value claims;  // ID token payload
};

}  // namespace

struct AuthClient::Impl {
  Deps d;
  Config cfg;
  bool inited = false;
  std::shared_ptr<bool> alive = std::make_shared<bool>(true);

  struct Pending {
    bool active = false;
    std::string verifier, state;
    std::int64_t expires = 0;
  } pending;

  // Device authorization grant (RFC 8628) in progress. device_id is bumped to abandon scheduled polls.
  struct Device {
    bool active = false;
    std::string device_code;
    std::int64_t interval = 5, expires = 0;
  } device;
  std::uint64_t device_id = 0;

  Tokens t;
  bool refreshing = false;
  bool force_next = false;  // run one more refresh after the one in flight
  std::vector<std::function<void(UserResult)>> waiters;
  std::uint64_t gen = 0;  // bumped by login and logout; stale refresh results are dropped

  explicit Impl(Deps deps) : d(deps) {}

  std::string Domain() const {
    std::string s = cfg.authentication_domain;
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
  }
  std::int64_t Now() const { return d.clock->NowUnixSeconds(); }

  // One slot per client and auth domain, so sandbox and production never read each other's token.
  std::string RefreshKey() const {
    return "immutable.passport.refresh_token|" + cfg.client_id + "|" + Normalize(Domain());
  }

  void PostForm(const std::string& path, const Params& params, std::function<void(HttpResponse)> cb) {
    HttpRequest req;
    req.method = "POST";
    req.url = Domain() + path;
    req.headers = {{"Content-Type", "application/x-www-form-urlencoded"}, {"Accept", "application/json"}};
    req.body = BuildQuery(params);
    d.http->Send(std::move(req), [weak = std::weak_ptr<bool>(alive), cb = std::move(cb)](HttpResponse r) {
      if (weak.expired()) return;  // client destroyed while the request was in flight
      cb(std::move(r));
    });
  }

  bool ValidateIdToken(const std::string& token, Value* claims, std::string* why) const {
    if (!DecodeJwtPayload(token, claims)) { *why = "ID token is not a valid JWT"; return false; }
    if (StrOr(*claims, "sub").empty()) { *why = "ID token has no sub"; return false; }
    if (Normalize(StrOr(*claims, "iss")) != Normalize(Domain())) { *why = "ID token issuer mismatch"; return false; }
    const Value* aud = claims->Find("aud");
    bool aud_ok = false;
    if (aud && aud->AsString()) aud_ok = *aud->AsString() == cfg.client_id;
    if (aud && aud->AsArray()) {
      for (const Value& a : *aud->AsArray()) if (a.AsString() && *a.AsString() == cfg.client_id) aud_ok = true;
    }
    if (!aud_ok) { *why = "ID token audience mismatch"; return false; }
    const Value* exp = claims->Find("exp");
    if (!exp || !exp->AsInt() || *exp->AsInt() <= Now() - cfg.clock_skew_leeway_seconds) { *why = "ID token expired"; return false; }
    return true;
  }

  // Turns a token endpoint response into tokens. `prev` supplies values a refresh response may omit.
  bool ParseTokens(const HttpResponse& r, bool is_refresh, const Tokens& prev, Tokens* out, Status* st) const {
    if (r.network_error) { *st = Fail(ErrorCode::kNetwork, r.error); return false; }
    Value v;
    const bool parsed = Value::Parse(r.body, &v) && v.IsObject();
    if (r.status < 200 || r.status >= 300) {
      const std::string err = parsed ? StrOr(v, "error") : std::string();
      const std::string desc = parsed ? StrOr(v, "error_description") : std::string();
      ErrorCode code = ErrorCode::kServer;
      if (is_refresh && err == "invalid_grant") code = ErrorCode::kSessionExpired;
      if (!is_refresh && (err == "access_denied" || err == "invalid_grant")) code = ErrorCode::kAccessDenied;
      std::string msg = !desc.empty() ? desc : err;
      if (msg.empty()) msg = "token endpoint returned HTTP " + std::to_string(r.status);
      *st = Fail(code, msg);
      return false;
    }
    if (!parsed) { *st = Fail(ErrorCode::kInvalidResponse, "token response is not a JSON object"); return false; }

    Tokens n;
    n.access = StrOr(v, "access_token");
    const Value* expires_in = v.Find("expires_in");
    if (n.access.empty() || !expires_in || !expires_in->AsInt() || *expires_in->AsInt() <= 0 ||
        *expires_in->AsInt() > kMaxExpiresInSeconds) {
      *st = Fail(ErrorCode::kInvalidResponse, "token response is missing access_token or expires_in");
      return false;
    }
    n.access_exp = Now() + *expires_in->AsInt();

    n.id = StrOr(v, "id_token");
    if (!n.id.empty()) {
      std::string why;
      if (!ValidateIdToken(n.id, &n.claims, &why)) { *st = Fail(ErrorCode::kInvalidResponse, why); return false; }
      n.id_exp = *n.claims.Find("exp")->AsInt();
      // A refresh must not switch the account: the subject is the one that signed in.
      const std::string prev_sub = StrOr(prev.claims, "sub");
      if (is_refresh && !prev_sub.empty() && StrOr(n.claims, "sub") != prev_sub) {
        *st = Fail(ErrorCode::kInvalidResponse, "refreshed ID token is for a different subject");
        return false;
      }
    } else if (is_refresh && !prev.id.empty()) {
      n.id = prev.id;  // refresh responses may omit the ID token
      n.claims = prev.claims;
      n.id_exp = prev.id_exp;
    } else {
      *st = Fail(ErrorCode::kInvalidResponse, "token response has no id_token");
      return false;
    }
    n.refresh = StrOr(v, "refresh_token");
    if (n.refresh.empty()) n.refresh = prev.refresh;  // not rotated
    *out = std::move(n);
    return true;
  }

  bool Fresh() const {
    return !t.access.empty() && !t.id.empty() && Now() + cfg.expiry_skew_seconds < t.access_exp &&
           Now() + cfg.expiry_skew_seconds < t.id_exp;
  }

  User MakeUser() const {
    User u;
    u.sub = StrOr(t.claims, "sub");
    u.email = StrOr(t.claims, "email");
    u.nickname = StrOr(t.claims, "nickname");
    u.username = StrOr(t.claims, "username");
    u.id_token = t.id;
    u.access_token = t.access;
    if (const Value* p = t.claims.Find("passport")) {
      const std::string eth = StrOr(*p, "zkevm_eth_address");
      const std::string admin = StrOr(*p, "zkevm_user_admin_address");
      if (!eth.empty() && !admin.empty()) {
        u.has_zkevm = true;
        u.zkevm_eth_address = eth;
        u.zkevm_user_admin_address = admin;
      }
    }
    return u;
  }

  Status ClearSession() {
    ++gen;
    t = Tokens{};
    if (d.store->Erase(RefreshKey())) return Status{};
    return Fail(ErrorCode::kSecureStore, "could not erase the stored refresh token");
  }

  // ---- public operations ----

  Status Init(Config c) {
    if (c.client_id.empty()) return Fail(ErrorCode::kInvalidConfig, "client_id is required");
    if (c.redirect_uri.empty()) return Fail(ErrorCode::kInvalidConfig, "redirect_uri is required");
    if (c.authentication_domain.rfind("https://", 0) != 0) {
      return Fail(ErrorCode::kInvalidConfig, "authentication_domain must be an https:// URL");
    }
    if (c.login_timeout_seconds <= 0 || c.expiry_skew_seconds < 0 || c.clock_skew_leeway_seconds < 0) {
      return Fail(ErrorCode::kInvalidConfig, "timeouts must be positive");
    }
    cfg = std::move(c);
    ResetPendingMemory();
    ++gen;
    t = Tokens{};
    std::string stored;
    if (d.store->Get(RefreshKey(), &stored)) t.refresh = std::move(stored);
    inited = true;
    RestorePending();
    return Status{};
  }

  Status BeginLogin(const DirectLogin& direct, std::string* url) {
    if (!inited) return Fail(ErrorCode::kInvalidConfig, "Init has not been called");
    if (!direct.method.empty() && !OneOf(direct.method, {"email", "google", "apple", "facebook"})) {
      return Fail(ErrorCode::kInvalidArgument, "unknown direct login method");
    }
    if (direct.method == "email" && direct.email.empty()) {
      return Fail(ErrorCode::kInvalidArgument, "email is required for email login");
    }
    if (!direct.marketing_consent.empty() &&
        !OneOf(direct.marketing_consent, {"opted_in", "unsubscribed", "subscribed"})) {
      return Fail(ErrorCode::kInvalidArgument, "unknown marketing consent status");
    }
    std::uint8_t v[32], s[32];
    if (!d.random->Fill(v, sizeof v) || !d.random->Fill(s, sizeof s)) {
      return Fail(ErrorCode::kRandom, "secure random source unavailable");
    }
    const std::string verifier = Base64UrlEncode(v, sizeof v);
    const std::string state = Base64UrlEncode(s, sizeof s);
    const auto challenge_bytes =
        d.hasher->Sha256(reinterpret_cast<const std::uint8_t*>(verifier.data()), verifier.size());
    const std::string challenge = Base64UrlEncode(challenge_bytes.data(), challenge_bytes.size());

    Params p = {{"response_type", "code"}, {"code_challenge", challenge}, {"code_challenge_method", "S256"},
                {"client_id", cfg.client_id}, {"redirect_uri", cfg.redirect_uri}, {"state", state}};
    if (!cfg.scope.empty()) p.push_back({"scope", cfg.scope});
    if (!cfg.audience.empty()) p.push_back({"audience", cfg.audience});
    if (!direct.method.empty()) {
      p.push_back({"direct", direct.method});
      if (direct.method == "email") p.push_back({"email", direct.email});
    }
    if (!direct.marketing_consent.empty()) p.push_back({"marketingConsent", direct.marketing_consent});
    if (!direct.trace_id.empty()) p.push_back({"im_passport_trace_id", direct.trace_id});

    CancelPending();
    pending = Pending{true, verifier, state, Now() + cfg.login_timeout_seconds};
    SavePending();
    *url = Domain() + "/authorize?" + BuildQuery(p);
    return Status{};
  }

  void CompleteLogin(const std::string& url, std::function<void(UserResult)> done) {
    if (!inited) return done(ErrorResult(ErrorCode::kInvalidConfig, "Init has not been called"));
    // Is it ours at all? Checked before anything else: a game deep link must never read as a failed login.
    const Redirect r = ParseRedirect(url, cfg.redirect_uri);
    if (!r.matched) return done(ErrorResult(ErrorCode::kNotARedirect, "not a Passport redirect"));
    // Ours, but nothing to complete (a duplicate delivery, or a login that already ended): ignored, not consumed.
    if (!pending.active) return done(ErrorResult(ErrorCode::kInvalidState, "no login in progress"));
    if (Now() > pending.expires) {
      CancelPending();
      return done(EndedError(ErrorCode::kInvalidState, "login expired; start again"));
    }
    // Anything that fails before the state matches leaves the login pending (consumed stays false): another app,
    // or a web page that can reach a loopback port, can fire our redirect (RFC 8252 section 8.6) and must not be
    // able to cancel it.
    if (!r.ok) return done(ErrorResult(ErrorCode::kInvalidResponse, r.reason));
    if (r.state.empty() || !ConstantTimeEqual(r.state, pending.state)) {
      return done(ErrorResult(ErrorCode::kInvalidState, "state mismatch"));
    }
    Pending p = std::move(pending);  // an authorization code is single-use
    pending = Pending{};
    ErasePendingStored();
    if (!r.error.empty()) {
      const ErrorCode c = r.error == "access_denied" ? ErrorCode::kAccessDenied : ErrorCode::kServer;
      return done(EndedError(c, r.error_description.empty() ? r.error : r.error_description));
    }
    if (r.code.empty()) return done(EndedError(ErrorCode::kInvalidResponse, "redirect is missing code"));

    const std::uint64_t g = ++gen;
    PostForm("/oauth/token",
             {{"grant_type", "authorization_code"}, {"client_id", cfg.client_id}, {"code_verifier", p.verifier},
              {"code", r.code}, {"redirect_uri", cfg.redirect_uri}},
             [this, g, done = std::move(done)](HttpResponse resp) { FinishLogin(resp, g, done); });
  }

  // Turns a successful token response into the signed-in session (both login flows end here).
  void FinishLogin(const HttpResponse& resp, std::uint64_t g, const std::function<void(UserResult)>& done) {
    Tokens n;
    Status st;
    const bool parsed = ParseTokens(resp, false, Tokens{}, &n, &st);
    if (g != gen) {  // logout or another login happened meanwhile
      if (parsed && !n.refresh.empty()) Revoke(n.refresh);  // do not leave a live orphan token
      return done(ErrorResult(ErrorCode::kInvalidState, "login superseded"));  // not consumed: a newer login owns the UI
    }
    if (!parsed) { UserResult e = ErrResult(st); e.consumed = true; return done(std::move(e)); }
    if (n.refresh.empty()) {
      // No refresh token issued: never keep a previous user's stored token.
      if (!d.store->Erase(RefreshKey())) {
        return done(EndedError(ErrorCode::kSecureStore, "could not clear the previous session"));
      }
    } else if (!d.store->Set(RefreshKey(), n.refresh)) {
      Revoke(n.refresh);
      return done(EndedError(ErrorCode::kSecureStore, "could not store the refresh token securely"));
    }
    ++gen;  // commit: any refresh started during the exchange is now stale
    t = std::move(n);
    UserResult ok;
    ok.user = MakeUser();
    ok.consumed = true;
    done(std::move(ok));
  }

  // Forgets the login in progress, in memory and in the store. Bumps gen so a code exchange already on the wire is
  // discarded (and its token revoked) instead of signing the player in after they cancelled.
  void CancelPending() {
    ResetPendingMemory();
    ++gen;
    ErasePendingStored();
  }
  void ResetPendingMemory() {
    pending = Pending{};
    device = Device{};
    ++device_id;
  }

  // A browser login can outlive the process (Android may kill the game while the player reads a code in a mail app).
  // The verifier and state are kept in the secure store, like the refresh token, until the login ends.
  std::string PendingKey() const {
    return "immutable.passport.pending_login|" + cfg.client_id + "|" + Normalize(Domain());
  }
  void SavePending() {
    Value v = Value::MakeObject();
    v.Set("v", pending.verifier).Set("s", pending.state).Set("e", pending.expires);
    d.store->Set(PendingKey(), v.ToJson());  // best effort: without it a login still works, it just cannot survive a kill
  }
  void ErasePendingStored() {
    if (inited) d.store->Erase(PendingKey());
  }
  void RestorePending() {
    std::string raw;
    Value v;
    if (!d.store->Get(PendingKey(), &raw) || !Value::Parse(raw, &v) || !v.IsObject()) return;
    const std::string verifier = StrOr(v, "v"), state = StrOr(v, "s");
    const Value* e = v.Find("e");
    if (verifier.empty() || state.empty() || !e || !e->AsInt() || *e->AsInt() <= Now()) {
      d.store->Erase(PendingKey());
      return;
    }
    pending = Pending{true, verifier, state, *e->AsInt()};
  }

  void BeginDeviceLogin(std::function<void(Status, DeviceCode)> started, std::function<void(UserResult)> done) {
    if (!inited) return started(Fail(ErrorCode::kInvalidConfig, "Init has not been called"), DeviceCode{});
    if (!d.scheduler) return started(Fail(ErrorCode::kInvalidConfig, "device login needs a scheduler"), DeviceCode{});
    CancelPending();  // replaces any login already in progress
    const std::uint64_t id = device_id;
    Params p = {{"client_id", cfg.client_id}};
    if (!cfg.scope.empty()) p.push_back({"scope", cfg.scope});
    if (!cfg.audience.empty()) p.push_back({"audience", cfg.audience});
    PostForm("/oauth/device/code", p,
             [this, id, started = std::move(started), done = std::move(done)](HttpResponse r) mutable {
               if (id != device_id) return started(Fail(ErrorCode::kInvalidState, "login superseded"), DeviceCode{});
               if (r.network_error) return started(Fail(ErrorCode::kNetwork, r.error), DeviceCode{});
               Value v;
               if (r.status < 200 || r.status >= 300 || !Value::Parse(r.body, &v) || !v.IsObject()) {
                 return started(Fail(ErrorCode::kServer, "device authorization returned HTTP " + std::to_string(r.status)),
                                DeviceCode{});
               }
               DeviceCode dc;
               dc.user_code = StrOr(v, "user_code");
               dc.verification_uri = StrOr(v, "verification_uri");
               dc.verification_uri_complete = StrOr(v, "verification_uri_complete");
               const std::string code = StrOr(v, "device_code");
               const Value* exp = v.Find("expires_in");
               const Value* iv = v.Find("interval");
               const bool https = dc.verification_uri.rfind("https://", 0) == 0 &&
                                  (dc.verification_uri_complete.empty() || dc.verification_uri_complete.rfind("https://", 0) == 0);
               if (code.empty() || dc.user_code.empty() || !https || !exp || !exp->AsInt() || *exp->AsInt() <= 0) {
                 return started(Fail(ErrorCode::kInvalidResponse, "device authorization response is invalid"), DeviceCode{});
               }
               dc.expires_in = std::min(*exp->AsInt(), cfg.login_timeout_seconds);
               device.active = true;
               device.device_code = code;
               device.expires = Now() + dc.expires_in;
               device.interval = iv && iv->AsInt() ? std::max<std::int64_t>(*iv->AsInt(), 1) : 5;  // honour the server's interval, however long
               started(Status{}, dc);
               SchedulePoll(id, std::move(done));
             });
  }

  void SchedulePoll(std::uint64_t id, std::function<void(UserResult)> done) {
    d.scheduler->After(static_cast<double>(device.interval),
                       [this, weak = std::weak_ptr<bool>(alive), id, done = std::move(done)]() mutable {
                         if (weak.expired() || id != device_id || !device.active) return;
                         Poll(id, std::move(done));
                       });
  }

  void Poll(std::uint64_t id, std::function<void(UserResult)> done) {
    if (Now() > device.expires) {
      device = Device{};
      return done(EndedError(ErrorCode::kInvalidState, "login expired; start again"));
    }
    const std::uint64_t g = gen;
    PostForm("/oauth/token",
             {{"grant_type", "urn:ietf:params:oauth:grant-type:device_code"}, {"client_id", cfg.client_id},
              {"device_code", device.device_code}},
             [this, id, g, done = std::move(done)](HttpResponse resp) mutable {
               if (id != device_id || !device.active) return;  // cancelled while in flight
               if (resp.network_error) {
                 device.interval += 5;  // RFC 8628 section 3.5: a timeout must slow polling down, not repeat at the same rate
                 return SchedulePoll(id, std::move(done));  // transient: keep polling to expiry
               }
               Value v;
               std::string err;
               if (resp.status >= 400 && Value::Parse(resp.body, &v) && v.IsObject()) err = StrOr(v, "error");
               if (err == "authorization_pending") return SchedulePoll(id, std::move(done));
               if (err == "slow_down") {
                 device.interval += 5;  // RFC 8628 section 3.5
                 return SchedulePoll(id, std::move(done));
               }
               device = Device{};
               if (err == "expired_token") return done(EndedError(ErrorCode::kInvalidState, "login expired; start again"));
               FinishLogin(resp, g, done);  // success, access_denied and anything else
             });
  }

  static UserResult ErrorResult(ErrorCode c, std::string m) { return ErrResult(Fail(c, std::move(m))); }
  // A failure that ends the login attempt (UserResult::consumed), as opposed to a redirect that is ignored.
  static UserResult EndedError(ErrorCode c, std::string m) {
    UserResult r = ErrorResult(c, std::move(m));
    r.consumed = true;
    return r;
  }

  void Revoke(const std::string& token) {
    PostForm("/oauth/revoke", {{"client_id", cfg.client_id}, {"token", token}, {"token_type_hint", "refresh_token"}},
             [](HttpResponse) {});
  }

  void GetUser(std::function<void(UserResult)> done) {
    if (!inited) return done(ErrorResult(ErrorCode::kInvalidConfig, "Init has not been called"));
    if (Fresh()) {
      UserResult ok;
      ok.user = MakeUser();
      return done(std::move(ok));
    }
    if (t.refresh.empty()) return done(ErrorResult(ErrorCode::kNotLoggedIn, "not logged in"));
    waiters.push_back(std::move(done));
    if (!refreshing) StartRefresh();  // single flight
  }

  void RefreshUser(std::function<void(UserResult)> done) {
    if (!inited) return done(ErrorResult(ErrorCode::kInvalidConfig, "Init has not been called"));
    if (t.refresh.empty()) return done(ErrorResult(ErrorCode::kNotLoggedIn, "not logged in"));
    waiters.push_back(std::move(done));
    if (refreshing) {
      force_next = true;  // the refresh in flight may have been issued before the caller's change
    } else {
      StartRefresh();
    }
  }

  void StartRefresh() {
    refreshing = true;
    const std::uint64_t g = gen;
    const Tokens prev = t;
    PostForm("/oauth/token", {{"grant_type", "refresh_token"}, {"client_id", cfg.client_id}, {"refresh_token", prev.refresh}},
             [this, g, prev](HttpResponse resp) {
               refreshing = false;
               const bool again = force_next;
               force_next = false;
               UserResult result;
               // A cancelled or restarted login also bumps gen, but the signed-in session is then unchanged and this
               // response is still its answer; dropping it would lose the rotated refresh token.
               if (g != gen && t.refresh != prev.refresh) {
                 // The session changed while this was in flight (login or logout). Answer the
                 // waiters from the current session instead of the stale response.
                 if (Fresh()) {
                   result.user = MakeUser();
                 } else if (!t.refresh.empty()) {
                   return StartRefresh();  // waiters stay queued
                 } else {
                   result = ErrorResult(ErrorCode::kNotLoggedIn, "not logged in");
                 }
               } else {
                 Tokens n;
                 Status st;
                 if (ParseTokens(resp, true, prev, &n, &st)) {
                   // ponytail: a failed write of a rotated token is ignored; the new token
                   // stays in memory and the old stored one may be dead after a restart.
                   if (n.refresh != prev.refresh) d.store->Set(RefreshKey(), n.refresh);
                   t = std::move(n);
                   if (again) return StartRefresh();  // waiters stay queued for the forced refresh
                   result.user = MakeUser();
                 } else {
                   KeepRotatedRefreshToken(resp, prev);
                   if (st.code == ErrorCode::kSessionExpired) ClearSession();
                   result = ErrResult(st);
                 }
               }
               auto ws = std::move(waiters);
               waiters.clear();
               for (auto& w : ws) w(result);
             });
  }

  // A 2xx refresh response whose ID token fails validation has still rotated the refresh
  // token server-side. Keep the new one, or the stored old token is dead on the next start.
  void KeepRotatedRefreshToken(const HttpResponse& resp, const Tokens& prev) {
    if (resp.network_error || resp.status < 200 || resp.status >= 300) return;
    Value v;
    if (!Value::Parse(resp.body, &v) || !v.IsObject()) return;
    const std::string rotated = StrOr(v, "refresh_token");
    if (rotated.empty() || rotated == prev.refresh) return;
    d.store->Set(RefreshKey(), rotated);
    t.refresh = rotated;
  }

  void Logout(std::function<void(Status)> done) {
    CancelPending();
    const std::string refresh = t.refresh.empty() && inited ? StoredRefresh() : t.refresh;
    const Status cleared = ClearSession();
    if (refresh.empty() || !inited) return done(cleared);
    PostForm("/oauth/revoke", {{"client_id", cfg.client_id}, {"token", refresh}, {"token_type_hint", "refresh_token"}},
             [cleared, done = std::move(done)](HttpResponse) { done(cleared); });
  }

  std::string StoredRefresh() {
    std::string s;
    d.store->Get(RefreshKey(), &s);
    return s;
  }

  std::string LogoutUrl() const {
    Params p = {{"client_id", cfg.client_id}};
    if (!cfg.logout_redirect_uri.empty()) p.push_back({"returnTo", cfg.logout_redirect_uri});
    return Domain() + "/im-logged-out?" + BuildQuery(p);
  }
};

AuthClient::AuthClient(Deps deps) : impl_(std::make_unique<Impl>(deps)) {}
AuthClient::~AuthClient() = default;
Status AuthClient::Init(Config c) { return impl_->Init(std::move(c)); }
Status AuthClient::BeginLogin(const DirectLogin& d, std::string* url) { return impl_->BeginLogin(d, url); }
void AuthClient::CancelLogin() { impl_->CancelPending(); }
void AuthClient::BeginDeviceLogin(std::function<void(Status, DeviceCode)> started, std::function<void(UserResult)> done) {
  impl_->BeginDeviceLogin(std::move(started), std::move(done));
}
void AuthClient::CompleteLogin(const std::string& u, std::function<void(UserResult)> done) {
  impl_->CompleteLogin(u, std::move(done));
}
void AuthClient::GetUser(std::function<void(UserResult)> done) { impl_->GetUser(std::move(done)); }
void AuthClient::RefreshUser(std::function<void(UserResult)> done) { impl_->RefreshUser(std::move(done)); }
bool AuthClient::HasStoredSession() const { return impl_->inited && !impl_->t.refresh.empty(); }
void AuthClient::Logout(std::function<void(Status)> done) { impl_->Logout(std::move(done)); }
std::string AuthClient::LogoutUrl() const { return impl_->LogoutUrl(); }

}  // namespace imtbl::passport
