#pragma once

// What a signed-in session offers other components (the wallet): fresh tokens for the current user, nothing about how
// they were obtained. Defined here, in the Auth plugin, because Wallet depends on Auth and not the other way round.
// A test or another login system can implement it.
#include <cstdint>
#include <functional>
#include <string>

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

struct User {
  std::string sub, email, nickname, username;
  std::string id_token, access_token;
  bool has_zkevm = false;
  std::string zkevm_eth_address, zkevm_user_admin_address;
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

class ITokenSource {
 public:
  virtual ~ITokenSource() = default;
  // A user with fresh tokens, refreshing first when they are expired or close to it. Concurrent calls share one
  // refresh. `done` runs exactly once.
  virtual void GetUser(std::function<void(UserResult)> done) = 0;
  // Like GetUser but always refreshes, so claims the server added since the last token show up.
  virtual void RefreshUser(std::function<void(UserResult)> done) = 0;
};

}  // namespace imtbl::passport
