#pragma once

// Seams the core depends on. The UE module supplies real implementations; tests use fakes.
// The core is single-threaded by contract: every call, and every callback an IHttpClient
// makes, happens on one thread (the UE game thread).
#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace imtbl::audience {

class IClock {
 public:
  virtual ~IClock() = default;
  virtual std::chrono::system_clock::time_point NowUtc() const = 0;
};

class IIdGenerator {
 public:
  virtual ~IIdGenerator() = default;
  virtual std::string NewId() = 0;  // lowercase hyphenated UUID
};

// Persistent storage rooted at the app's persistent data directory. Paths are relative,
// use '/' separators, and parent directories are created on write.
class IFileStore {
 public:
  virtual ~IFileStore() = default;
  virtual bool ReadAll(const std::string& path, std::string* out) = 0;
  // Must replace the file atomically (write temp, then rename).
  virtual bool WriteAtomic(const std::string& path, const std::string& data) = 0;
  // Overwrites an existing file without a temp file. False if the file does not exist or the write fails; never creates one.
  virtual bool WriteInPlace(const std::string& path, const std::string& data) = 0;
  // True when the file is gone afterwards, so a missing file counts. False means it is still there (a locked file).
  virtual bool Remove(const std::string& path) = 0;
  virtual bool Exists(const std::string& path) = 0;  // file or directory
  // File names only. False when the folder exists but could not be read; a missing folder is an empty one.
  virtual bool List(const std::string& dir, std::vector<std::string>* out) = 0;
  // Names the data folder, so what the core keeps in memory about it is shared by every store over the same folder.
  virtual std::string Location() const { return std::string(); }
};

struct HttpRequest {
  std::string method;  // "POST" or "PUT"
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
};

struct HttpResponse {
  int status = 0;
  bool network_error = false;  // no HTTP response (DNS, timeout, offline)
  std::string error;           // set with network_error
  std::string body;
  std::string retry_after;     // raw Retry-After header, empty if absent
};

class IHttpClient {
 public:
  virtual ~IHttpClient() = default;
  // Starts the request and calls done exactly once, on the core's thread. Must apply a timeout.
  virtual void Send(HttpRequest request, std::function<void(HttpResponse)> done) = 0;
};

}  // namespace imtbl::audience
