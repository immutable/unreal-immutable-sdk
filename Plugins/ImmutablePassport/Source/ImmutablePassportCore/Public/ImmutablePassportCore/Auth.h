#pragma once

// Passport sign-in: Authorization Code + PKCE (RFC 7636) in the system browser (RFC 8252),
// token exchange, refresh, logout. Single-threaded; no engine dependency.
//
// Storage policy: only the refresh token is persisted, and only in ISecureStore. Access and
// ID tokens live in memory, so a cold start costs one refresh call.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ImmutablePassportCore/Ports.h"

namespace imtbl::passport {

enum class ErrorCode {
  kNone,
  kInvalidConfig,
  kInvalidArgument,
  kInvalidState,      // no login in progress, state mismatch, login expired
  kNotARedirect,      // the URL is not our redirect URI; the login in progress is untouched
  kAccessDenied,      // user declined, or the server refused the login
  kNetwork,           // no response; the session is kept
  kServer,            // unexpected HTTP status; the session is kept
  kInvalidResponse,   // response failed validation
  kNotLoggedIn,
  kSessionExpired,    // refresh token rejected; the session was cleared
  kSecureStore,       // could not persist the refresh token; the login was discarded
  kRandom,            // CSPRNG failure
};

struct Status {
  ErrorCode code = ErrorCode::kNone;
  std::string message;
  bool ok() const { return code == ErrorCode::kNone; }
};

struct Config {
  std::string client_id;
  std::string authentication_domain = "https://auth.immutable.com";  // must be https
  std::string redirect_uri;
  std::string logout_redirect_uri;  // optional
  std::string scope = "openid offline_access profile email transact";
  std::string audience = "platform_api";
  std::int64_t login_timeout_seconds = 600;
  std::int64_t expiry_skew_seconds = 30;  // refresh this early
  // Tolerated device-clock error when checking a received ID token's exp. Without it a clock
  // that runs fast would reject every login and burn a rotated refresh token.
  std::int64_t clock_skew_leeway_seconds = 300;
};

struct DirectLogin {
  std::string method;  // "", "email", "google", "apple", "facebook"
  std::string email;   // required for "email"
  std::string marketing_consent;  // "opted_in", "unsubscribed", "subscribed" or empty
  std::string trace_id;
};

struct User {
  std::string sub, email, nickname, username;
  std::string id_token, access_token;
  bool has_zkevm = false;
  std::string zkevm_eth_address, zkevm_user_admin_address;
};

// What to show the player for a device login (RFC 8628): they open verification_uri on another device and type
// user_code, or scan verification_uri_complete (which already carries the code).
struct DeviceCode {
  std::string user_code, verification_uri, verification_uri_complete;
  std::int64_t expires_in = 0;
};

struct UserResult {
  Status status;
  User user;
  // True when this result ends a login attempt (success, or a failure the player should hear about). False when the
  // call was ignored and any login in progress is untouched: not our redirect, a duplicate redirect with nothing
  // pending, a malformed or wrong-state redirect, or a login superseded by a newer one. Only act on consumed
  // results from CompleteLogin and BeginDeviceLogin; GetUser, RefreshUser and the like always leave it false.
  bool consumed = false;
};

class AuthClient {
 public:
  struct Deps {
    IClock* clock;
    IRandom* random;
    IHasher* hasher;
    ISecureStore* store;
    IHttpClient* http;
    IScheduler* scheduler = nullptr;  // only BeginDeviceLogin needs it
  };
  explicit AuthClient(Deps deps);
  ~AuthClient();
  AuthClient(const AuthClient&) = delete;
  AuthClient& operator=(const AuthClient&) = delete;

  // Validates config and loads any stored refresh token.
  Status Init(Config config);

  // Starts a login and returns the URL to open in the system browser. Replaces any login
  // already in progress (the user may have dismissed the browser).
  Status BeginLogin(const DirectLogin& direct, std::string* url);
  // Call when the user dismisses the browser without finishing.
  void CancelLogin();
  // Call with every deep link / redirect the app receives. Links that are not our redirect
  // URI get kNotARedirect. Malformed links and links with a wrong state are rejected too, and
  // all of these leave the login in progress (only a matching state consumes it).
  void CompleteLogin(const std::string& redirect_url, std::function<void(UserResult)> done);

  // Device authorization grant (RFC 8628), for platforms with no browser to redirect back from (consoles, set-top
  // boxes). `started` runs once, with the code to show. `done` runs once when the player approves, declines or the
  // code expires, unless `started` reported an error (then `done` never runs). Cancelled by CancelLogin, Logout
  // or a new login. Needs the backend to support the grant; see docs/native-passport-scope.md question 2.
  void BeginDeviceLogin(std::function<void(Status, DeviceCode)> started, std::function<void(UserResult)> done);

  // Callbacks are invoked exactly once, except that destroying the client silences any that
  // are still pending.
  //
  // Returns a user with fresh tokens, refreshing first when they are expired or close to it.
  // Concurrent calls share one refresh.
  void GetUser(std::function<void(UserResult)> done);
  // Like GetUser but always refreshes, so claims the server added since the last token (e.g. a newly registered
  // zkEVM address) show up. Concurrent calls share the refresh.
  void RefreshUser(std::function<void(UserResult)> done);
  bool HasStoredSession() const;

  // Always clears the local session. Revokes the refresh token first on a best-effort basis;
  // a failed revoke does not fail the logout.
  void Logout(std::function<void(Status)> done);
  // Browser logout URL (federated logout), for the caller to open if it wants one.
  std::string LogoutUrl() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace imtbl::passport
