// Engage hooks, restrictive remote config and the setup self-check. Kept apart from Audience.cpp, which is the core.
// Not a code change: edited once to time an incremental CI build with the build cache.
#include <algorithm>

#include "ImmutableAudienceCore/Audience.h"
#include "ImmutableAudienceCore/Constants.h"

namespace imtbl::audience {
namespace {

std::string BaseOf(const Config& c) { return c.base_url.empty() ? kProductionBaseUrl : c.base_url; }

bool StartsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

SkanCoarse CoarseFrom(const std::string& s) {
  if (s == "low") return SkanCoarse::kLow;
  if (s == "medium") return SkanCoarse::kMedium;
  if (s == "high") return SkanCoarse::kHigh;
  return SkanCoarse::kNone;
}

}  // namespace

bool Client::IsBlocked(const std::string& name) const {
  if (!enabled_) return true;
  return std::find(config_.blocked_events.begin(), config_.blocked_events.end(), name) != config_.blocked_events.end() ||
         std::find(remote_blocked_.begin(), remote_blocked_.end(), name) != remote_blocked_.end();
}

Result Client::RegisterPushToken(const std::string& token, PushProvider provider) {
  if (!initialized_) return Result::Ok();
  if (token.empty() || token.size() > 4096) return Result::Fail("push token must be 1 to 4096 characters");
  if (!CanIdentify(consent_)) return Result::Ok();
  const char* name = provider == PushProvider::kApns ? "apns" : "fcm";
  const std::string record = std::string(name) + ":" + token;
  std::string last;
  if (d_.files.ReadAll(kPushTokenFile, &last) && last == record) return Result::Ok();  // already sent
  d_.files.WriteAtomic(kPushTokenFile, record);
  Value props = Value::MakeObject();
  props.Set("provider", name).Set("token", token);
  EnqueueTrack("push_token_registered", props, SessionId(), std::nullopt);
  return Result::Ok();
}

Result Client::SetPushPermission(bool granted) {
  if (!initialized_ || !CanTrack(consent_)) return Result::Ok();
  std::string last;
  const std::string now = granted ? "1" : "0";
  if (d_.files.ReadAll(kPushPermissionFile, &last) && last == now) return Result::Ok();
  d_.files.WriteAtomic(kPushPermissionFile, now);
  Value props = Value::MakeObject();
  props.Set("granted", granted);
  EnqueueTrack("push_permission_changed", props, SessionId(), std::nullopt);
  return Result::Ok();
}

Result Client::ApplyRemoteConfig(const std::string& json) {
  if (!initialized_) return Result::Ok();
  Value v;
  if (!Value::Parse(json, &v) || !v.IsObject()) return Result::Fail("remote config is not a JSON object");
  if (const Value* e = v.Find("enabled")) {
    if (const bool* b = e->AsBool()) enabled_ = *b;
  }
  if (const Value* f = v.Find("flushIntervalSeconds")) {
    // Slower only: a backend must not make the SDK chattier than the game chose.
    if (const std::int64_t* i = f->AsInt()) config_.flush_interval_seconds = std::max<int>(config_.flush_interval_seconds, static_cast<int>(std::min<std::int64_t>(*i, 3600)));
  }
  if (const Value* b = v.Find("blockedEvents")) {
    if (const Value::Array* a = b->AsArray()) {
      remote_blocked_.clear();
      for (const Value& n : *a) {
        if (const std::string* s = n.AsString()) remote_blocked_.push_back(*s);
      }
    }
  }
  if (const Value* r = v.Find("skanRules")) {
    if (const Value::Array* a = r->AsArray(); a && attribution_) {
      std::vector<SkanRule> rules;
      for (const Value& item : *a) {
        SkanRule rule;
        if (const Value* x = item.Find("event"); x && x->AsString()) rule.event = *x->AsString();
        if (const Value* x = item.Find("fine"); x && x->AsInt()) rule.fine = static_cast<int>(*x->AsInt());
        if (const Value* x = item.Find("coarse"); x && x->AsString()) rule.coarse = CoarseFrom(*x->AsString());
        if (const Value* x = item.Find("lockWindow"); x && x->AsBool()) rule.lock_window = *x->AsBool();
        if (const Value* x = item.Find("minValue")) {
          if (const double* d = x->AsDouble()) rule.min_value = *d;
          else if (const std::int64_t* i = x->AsInt()) rule.min_value = static_cast<double>(*i);
        }
        rules.push_back(std::move(rule));
      }
      const std::size_t dropped = attribution_->SetSkanRules(std::move(rules));
      if (dropped) Log("remote config: dropped " + std::to_string(dropped) + " invalid skan rule(s)");
    }
  }
  return Result::Ok();
}

void Client::FetchRemoteConfig() {
  HttpRequest req;
  req.method = "GET";
  req.url = BaseOf(config_) + kConfigPath;
  req.headers = {{kPublishableKeyHeader, config_.publishable_key}};
  std::weak_ptr<bool> alive = alive_;
  d_.http.Send(std::move(req), [this, alive](HttpResponse r) {
    if (alive.expired()) return;
    if (r.status >= 200 && r.status < 300) {
      const Result applied = ApplyRemoteConfig(r.body);
      if (!applied.ok) Log("remote config ignored: " + applied.message);
    } else {
      Log("remote config not applied (status " + std::to_string(r.status) + "); using the local settings");
    }
  });
}

std::vector<std::string> Client::Diagnose(const Config& c) {
  std::vector<std::string> w;
  if (c.publishable_key.empty()) w.push_back("no publishable key: nothing is sent");
  if (!c.base_url.empty() && !StartsWith(c.base_url, "https://")) w.push_back("base url is not https: events and the key travel in clear text");
  if (c.consent == ConsentLevel::kFull) w.push_back("default consent is Full: only right if your legal basis allows it before the player chooses");
  if (c.flush_size > kMaxBatchSize) w.push_back("flush size is above " + std::to_string(kMaxBatchSize) + ", the server's batch limit");
  if (c.enable_mobile_attribution && !c.attribution) w.push_back("mobile attribution is on but this platform has no provider");
  if (!c.skan_rules.empty() && !(c.enable_mobile_attribution && c.attribution)) w.push_back("skan rules are set but attribution is off: they never fire");
  for (const SkanRule& r : c.skan_rules) {
    if (r.event.empty() || r.fine < 0 || r.fine > 63 || (r.lock_window && r.coarse == SkanCoarse::kNone)) {
      w.push_back("skan rule for '" + r.event + "' is invalid (fine 0-63, a lock needs a coarse value) and is dropped");
    }
  }
  return w;
}

Client::Status Client::GetStatus() {
  Status s;
  s.initialized = initialized_;
  s.consent = consent_;
  s.enabled = enabled_;
  s.warnings = warnings_;
  if (initialized_) {
    s.queued_on_disk = queue_->DiskCount();
    s.consent_syncs_pending = consent_syncs_.size();
  }
  return s;
}

}  // namespace imtbl::audience
