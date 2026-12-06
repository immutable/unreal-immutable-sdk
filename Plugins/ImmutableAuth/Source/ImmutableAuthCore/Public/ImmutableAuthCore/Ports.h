#pragma once

// Seams the core depends on. The UE module supplies real implementations; tests use fakes.
// Single-threaded by contract: every call, and every callback an IHttpClient makes, happens
// on one thread (the UE game thread).
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace imtbl::passport {

class IClock {
 public:
  virtual ~IClock() = default;
  virtual std::int64_t NowUnixSeconds() const = 0;
};

// Cryptographically secure random bytes (OS CSPRNG). Returning false aborts whatever
// needed them; the core never falls back to a weaker source.
class IRandom {
 public:
  virtual ~IRandom() = default;
  virtual bool Fill(std::uint8_t* out, std::size_t len) = 0;
};

// SHA-256 from a vetted implementation (engine, OS or audited library). The core contains
// no hash code of its own.
class IHasher {
 public:
  virtual ~IHasher() = default;
  virtual std::array<std::uint8_t, 32> Sha256(const std::uint8_t* data, std::size_t len) = 0;
};

// OS-protected secret storage (Keychain, Android Keystore, DPAPI). Not a plain file.
class ISecureStore {
 public:
  virtual ~ISecureStore() = default;
  virtual bool Get(const std::string& key, std::string* out) = 0;  // false if absent
  virtual bool Set(const std::string& key, const std::string& value) = 0;
  virtual bool Erase(const std::string& key) = 0;  // true if gone afterwards
};

// Runs a callback once after a delay, on the core's thread (UE: FTSTicker). Used for polling. The callback may run
// after the core object that scheduled it is gone, so the core guards against that itself.
class IScheduler {
 public:
  virtual ~IScheduler() = default;
  virtual void After(double seconds, std::function<void()> fn) = 0;
};

struct HttpRequest {
  std::string method;  // "GET" or "POST"
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
};

struct HttpResponse {
  int status = 0;
  bool network_error = false;  // no HTTP response (DNS, TLS, timeout, offline)
  std::string error;           // set with network_error
  std::string body;
};

class IHttpClient {
 public:
  virtual ~IHttpClient() = default;
  // Starts the request and calls done exactly once, on the core's thread. Must verify TLS
  // and apply a timeout.
  virtual void Send(HttpRequest request, std::function<void(HttpResponse)> done) = 0;
};

}  // namespace imtbl::passport
