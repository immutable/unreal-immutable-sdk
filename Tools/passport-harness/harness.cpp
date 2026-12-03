// Manual end-to-end harness: runs the real core (AuthClient + WalletClient) against the live Immutable services
// from a plain terminal, to answer the questions the fakes cannot: does the Magic TEE, the relayer and the guardian
// accept a non-browser caller? Not shipped; not a test; talks to real servers.
//
//   passport_harness --client-id ID --redirect-uri URI [--mainnet]
//
// It prints a login URL; open it, sign in, then paste the URL the browser ends up on (the redirect, even if the
// page itself fails to load) back here. Then type EIP-1193 requests:  METHOD [JSON-params-array]
// Tokens live in memory only: nothing is written to disk.
#include <CommonCrypto/CommonDigest.h>
#include <Security/Security.h>
#include <curl/curl.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <queue>
#include <string>
#include <thread>

#include "ImmutablePassportCore/Auth.h"
#include "ImmutablePassportCore/Value.h"
#include "ImmutablePassportCore/Wallet.h"

using namespace imtbl::passport;
using Clock_ = std::chrono::steady_clock;

namespace {

// One thread, one queue: callbacks never run inside the call that scheduled them, like the engine's game thread.
struct Loop final : IScheduler {
  std::queue<std::function<void()>> ready;
  std::multimap<Clock_::time_point, std::function<void()>> timers;
  void Post(std::function<void()> f) { ready.push(std::move(f)); }
  void After(double s, std::function<void()> f) override {
    timers.emplace(Clock_::now() + std::chrono::milliseconds(static_cast<long>(s * 1000)), std::move(f));
  }
  void RunUntilIdle() {
    for (;;) {
      if (!ready.empty()) {
        auto f = std::move(ready.front());
        ready.pop();
        f();
      } else if (!timers.empty()) {
        auto it = timers.begin();
        std::this_thread::sleep_until(it->first);
        auto f = std::move(it->second);
        timers.erase(it);
        f();
      } else {
        return;
      }
    }
  }
};

size_t Collect(char* p, size_t s, size_t n, void* out) {
  static_cast<std::string*>(out)->append(p, s * n);
  return s * n;
}

struct CurlHttp final : IHttpClient {
  explicit CurlHttp(Loop* l) : loop(l) {}
  Loop* loop;
  void Send(HttpRequest r, std::function<void(HttpResponse)> done) override {
    HttpResponse resp;
    CURL* c = curl_easy_init();
    curl_slist* h = nullptr;
    for (auto& kv : r.headers) h = curl_slist_append(h, (kv.first + ": " + kv.second).c_str());
    curl_easy_setopt(c, CURLOPT_URL, r.url.c_str());
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");  // TLS verification stays on (curl default)
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, Collect);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &resp.body);
    if (r.method == "POST") {
      curl_easy_setopt(c, CURLOPT_POST, 1L);
      curl_easy_setopt(c, CURLOPT_POSTFIELDS, r.body.c_str());
      curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(r.body.size()));
    }
    const CURLcode rc = curl_easy_perform(c);
    if (rc != CURLE_OK) {
      resp.network_error = true;
      resp.error = curl_easy_strerror(rc);
    } else {
      long code = 0;
      curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
      resp.status = static_cast<int>(code);
    }
    if (std::getenv("HARNESS_TRACE"))
      std::fprintf(stderr, "[http] %s %s -> %d%s\n", r.method.c_str(), r.url.c_str(), resp.status,
                   resp.network_error ? (" " + resp.error).c_str() : "");
    curl_slist_free_all(h);
    curl_easy_cleanup(c);
    loop->Post([done = std::move(done), resp = std::move(resp)]() mutable { done(std::move(resp)); });
  }
};

struct SysClock final : IClock {
  std::int64_t NowUnixSeconds() const override {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
  }
};
struct SysRandom final : IRandom {
  bool Fill(std::uint8_t* out, std::size_t n) override { return SecRandomCopyBytes(kSecRandomDefault, n, out) == errSecSuccess; }
};
struct CcHasher final : IHasher {
  std::array<std::uint8_t, 32> Sha256(const std::uint8_t* d, std::size_t n) override {
    std::array<std::uint8_t, 32> o{};
    CC_SHA256(d, static_cast<CC_LONG>(n), o.data());
    return o;
  }
};
struct MemStore final : ISecureStore {  // process memory only; the harness never writes a token to disk
  std::map<std::string, std::string> m;
  bool Get(const std::string& k, std::string* o) override { auto i = m.find(k); if (i == m.end()) return false; *o = i->second; return true; }
  bool Set(const std::string& k, const std::string& v) override { m[k] = v; return true; }
  bool Erase(const std::string& k) override { m.erase(k); return true; }
};

}  // namespace

int main(int argc, char** argv) {
  std::string client_id, redirect;
  bool mainnet = false;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--client-id" && i + 1 < argc) client_id = argv[++i];
    else if (a == "--redirect-uri" && i + 1 < argc) redirect = argv[++i];
    else if (a == "--mainnet") mainnet = true;
  }
  if (client_id.empty() || redirect.empty()) {
    std::fprintf(stderr, "usage: passport_harness --client-id ID --redirect-uri URI [--mainnet]\n");
    return 2;
  }
  if (mainnet) {
    std::fprintf(stderr, "Refusing mainnet: this harness is for the sandbox until the wallet has had a security review.\n");
    return 2;
  }
  curl_global_init(CURL_GLOBAL_DEFAULT);
  Loop loop;
  CurlHttp http(&loop);
  SysClock clock;
  SysRandom rnd;
  CcHasher hasher;
  MemStore store;
  AuthClient auth({&clock, &rnd, &hasher, &store, &http});
  Config cfg;
  cfg.client_id = client_id;
  cfg.redirect_uri = redirect;
  Status st = auth.Init(cfg);
  if (!st.ok()) { std::fprintf(stderr, "init: %s\n", st.message.c_str()); return 1; }
  std::string url;
  st = auth.BeginLogin({}, &url);
  if (!st.ok()) { std::fprintf(stderr, "login: %s\n", st.message.c_str()); return 1; }
  std::printf("Open this URL, sign in, then paste the final redirect URL:\n\n%s\n\n> ", url.c_str());
  std::string line;
  if (!std::getline(std::cin, line)) return 1;
  bool ok = false;
  auth.CompleteLogin(line, [&](UserResult r) {
    ok = r.status.ok();
    std::printf("login: %s%s\n", ok ? "ok, sub=" : "FAILED ", ok ? r.user.sub.c_str() : r.status.message.c_str());
  });
  loop.RunUntilIdle();
  if (!ok) return 1;

  WalletClient wallet({&loop, &http, &auth}, WalletConfig::Testnet());
  std::printf("Type: METHOD [JSON params array]   e.g.  eth_requestAccounts   or   eth_getBalance [\"0x..\",\"latest\"]\n");
  while (std::printf("> "), std::fflush(stdout), std::getline(std::cin, line)) {
    if (line.empty()) continue;
    if (line == "quit" || line == "exit") break;
    const auto sp = line.find(' ');
    const std::string method = line.substr(0, sp);
    Value params = Value::MakeArray();
    if (sp != std::string::npos) {
      Value parsed;
      if (!Value::Parse(line.substr(sp + 1), &parsed) || !parsed.AsArray()) { std::printf("params must be a JSON array\n"); continue; }
      params = parsed;
    }
    wallet.Request(method, params, [](RpcResult r) {
      if (r.ok()) std::printf("result: %s\n", r.result.ToJson().c_str());
      else std::printf("error %d: %s\n", r.error.code, r.error.message.c_str());
    });
    loop.RunUntilIdle();
  }
  return 0;
}
