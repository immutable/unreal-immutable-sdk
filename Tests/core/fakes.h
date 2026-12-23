#pragma once

#include <map>
#include <set>

#include "ImmutableAudienceCore/Audience.h"

namespace fakes {

using namespace imtbl::audience;

class FakeClock : public IClock {
 public:
  // 2026-01-02T03:04:05Z
  std::chrono::system_clock::time_point now{std::chrono::seconds(1767323045)};
  std::chrono::system_clock::time_point NowUtc() const override { return now; }
  void Advance(std::chrono::milliseconds d) { now += std::chrono::duration_cast<std::chrono::system_clock::duration>(d); }
  void AdvanceSeconds(long long s) { Advance(std::chrono::milliseconds(s * 1000)); }
};

class SeqIds : public IIdGenerator {
 public:
  std::string NewId() override {
    char buf[40];
    std::snprintf(buf, sizeof buf, "00000000-0000-4000-8000-%012d", ++n_);
    return buf;
  }

 private:
  int n_ = 0;
};

class FakeFiles : public IFileStore {
 public:
  std::map<std::string, std::string> files;
  bool fail_writes = false;  // every write fails, atomic or in place
  int fail_next_writes = 0;  // fails this many writes, then succeeds
  bool fail_removes = false;  // Remove leaves the file in place
  bool fail_replaces = false;  // the .tmp is written whole but never replaces the file, as on a locked file
  std::function<bool(const std::string&)> fail_write_if;  // fails the writes to the paths this returns true for
  std::function<void(const std::string&)> before_remove;  // called with the path before every Remove
  std::set<std::string> undeletable;  // paths whose Remove fails while they exist, as for a file locked by another process
  std::set<std::string> unreadable;  // paths ReadAll cannot read
  std::set<std::string> unreadable_dirs;  // folders List cannot read

  FakeFiles() {
    static int next = 0;
    root_ = "fake-" + std::to_string(++next);
  }
  std::string Location() const override { return root_; }

  bool ReadAll(const std::string& p, std::string* out) override {
    auto it = files.find(p);
    if (it == files.end() || unreadable.count(p)) return false;
    *out = it->second;
    return true;
  }
  bool WriteAtomic(const std::string& p, const std::string& d) override {
    if (fail_writes || (fail_write_if && fail_write_if(p))) return false;
    if (fail_next_writes > 0) {
      fail_next_writes -= 1;
      return false;
    }
    if (fail_replaces) {
      files[p + ".tmp"] = d;
      return false;
    }
    files.erase(p + ".tmp");  // the replace consumes the .tmp
    files[p] = d;
    return true;
  }
  bool WriteInPlace(const std::string& p, const std::string& d) override {
    if (fail_writes || (fail_write_if && fail_write_if(p))) return false;
    if (fail_next_writes > 0) {
      fail_next_writes -= 1;
      return false;
    }
    auto it = files.find(p);
    if (it == files.end()) return false;
    it->second = d;
    return true;
  }
  bool Remove(const std::string& p) override {
    if (before_remove) before_remove(p);
    if (!files.count(p)) return true;  // gone, as the port promises
    if (fail_removes || undeletable.count(p)) return false;
    files.erase(p);
    return true;
  }
  bool Exists(const std::string& p) override {
    if (files.count(p)) return true;
    const std::string prefix = p + "/";
    for (const auto& f : files) if (f.first.compare(0, prefix.size(), prefix) == 0) return true;
    return false;
  }
  bool List(const std::string& dir, std::vector<std::string>* out) override {
    out->clear();
    if (unreadable_dirs.count(dir)) return false;
    const std::string prefix = dir + "/";
    for (const auto& f : files) {
      if (f.first.compare(0, prefix.size(), prefix) != 0) continue;
      const std::string rest = f.first.substr(prefix.size());
      if (rest.find('/') == std::string::npos) out->push_back(rest);
    }
    return true;
  }
  // For assertions: what List finds.
  std::vector<std::string> List(const std::string& dir) {
    std::vector<std::string> out;
    List(dir, &out);
    return out;
  }

 private:
  std::string root_;
};

class FakeHttp : public IHttpClient {
 public:
  std::vector<HttpRequest> requests;
  std::function<HttpResponse(const HttpRequest&)> handler = [](const HttpRequest&) {
    HttpResponse r;
    r.status = 200;
    r.body = "{}";
    return r;
  };
  bool defer = false;  // hold responses until Complete()
  std::vector<std::function<void()>> pending;

  void Send(HttpRequest req, std::function<void(HttpResponse)> done) override {
    requests.push_back(req);
    HttpResponse r = handler(req);
    if (defer) {
      pending.push_back([done, r] { done(r); });
    } else {
      done(r);
    }
  }
  void CompleteAll() {
    auto p = std::move(pending);
    pending.clear();
    for (auto& f : p) f();
  }
  static HttpResponse Status(int status, std::string body = "", std::string retry_after = "") {
    HttpResponse r;
    r.status = status;
    r.body = std::move(body);
    r.retry_after = std::move(retry_after);
    return r;
  }
  static HttpResponse NetworkError(std::string why) {
    HttpResponse r;
    r.network_error = true;
    r.error = std::move(why);
    return r;
  }
};

// Messages sent in POST bodies, in order.
inline std::vector<Value> SentMessages(const FakeHttp& http) {
  std::vector<Value> out;
  for (const auto& r : http.requests) {
    if (r.method != "POST") continue;
    Value body;
    if (!Value::Parse(r.body, &body)) continue;
    const Value* m = body.Find("messages");
    if (m && m->AsArray()) out.insert(out.end(), m->AsArray()->begin(), m->AsArray()->end());
  }
  return out;
}

// eventName for tracks, type otherwise.
inline std::string Label(const Value& msg) {
  if (const Value* e = msg.Find("eventName")) if (e->AsString()) return *e->AsString();
  if (const Value* t = msg.Find("type")) if (t->AsString()) return *t->AsString();
  return "?";
}

inline std::string Labels(const std::vector<Value>& msgs) {
  std::string s;
  for (const auto& m : msgs) s += (s.empty() ? "" : ",") + Label(m);
  return s;
}

inline std::string Str(const Value& msg, const char* key) {
  const Value* v = msg.Find(key);
  return v && v->AsString() ? *v->AsString() : "<absent>";
}

}  // namespace fakes
