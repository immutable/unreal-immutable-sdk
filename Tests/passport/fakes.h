#pragma once

#include <map>

#include "ImmutablePassportCore/Auth.h"
#include "test_sha256.h"
#include "ImmutablePassportCore/Crypto.h"
#include "ImmutablePassportCore/Url.h"
#include "ImmutablePassportCore/Value.h"

namespace fakes {

using namespace imtbl::passport;

struct FakeClock : IClock {
  std::int64_t now = 1767323045;
  std::int64_t NowUnixSeconds() const override { return now; }
};

struct FakeRandom : IRandom {
  int counter = 0;
  bool fail = false;
  bool Fill(std::uint8_t* out, std::size_t len) override {
    if (fail) return false;
    for (std::size_t i = 0; i < len; ++i) out[i] = static_cast<std::uint8_t>(++counter);
    return true;
  }
};

struct FakeStore : ISecureStore {
  std::map<std::string, std::string> m;
  bool fail_set = false, fail_erase = false;
  bool Get(const std::string& k, std::string* o) override {
    auto it = m.find(k);
    if (it == m.end()) return false;
    *o = it->second;
    return true;
  }
  bool Set(const std::string& k, const std::string& v) override {
    if (fail_set) return false;
    m[k] = v;
    return true;
  }
  bool Erase(const std::string& k) override {
    if (fail_erase) return false;
    m.erase(k);
    return true;
  }
};

struct FakeHttp : IHttpClient {
  std::vector<HttpRequest> requests;
  std::function<HttpResponse(const HttpRequest&)> handler;
  bool defer = false;
  std::vector<std::function<void()>> pending;
  void Send(HttpRequest req, std::function<void(HttpResponse)> done) override {
    requests.push_back(req);
    auto run = [this, req, done = std::move(done)]() { done(handler(req)); };
    if (defer) pending.push_back(std::move(run));
    else run();
  }
  void Release() {
    auto p = std::move(pending);
    pending.clear();
    for (auto& f : p) f();
  }
};

inline std::string MakeJwt(const Value& payload) {
  const std::string h = "{\"alg\":\"RS256\",\"typ\":\"JWT\"}";
  const std::string p = payload.ToJson();
  return Base64UrlEncode(reinterpret_cast<const std::uint8_t*>(h.data()), h.size()) + "." +
         Base64UrlEncode(reinterpret_cast<const std::uint8_t*>(p.data()), p.size()) + ".c2ln";
}

inline std::map<std::string, std::string> ParseForm(const std::string& body) {
  std::map<std::string, std::string> out;
  std::size_t start = 0;
  while (start <= body.size()) {
    std::size_t amp = body.find('&', start);
    if (amp == std::string::npos) amp = body.size();
    const std::string pair = body.substr(start, amp - start);
    start = amp + 1;
    const std::size_t eq = pair.find('=');
    std::string k, v;
    PercentDecode(pair.substr(0, eq), &k);
    if (eq != std::string::npos) PercentDecode(pair.substr(eq + 1), &v);
    out[k] = v;
  }
  return out;
}

}  // namespace fakes
