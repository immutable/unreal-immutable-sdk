#include "ImmutableAudienceCore/Attribution.h"

#include <algorithm>
#include <cstdlib>

#include "ImmutableAudienceCore/Stores.h"

namespace imtbl::audience {
namespace {
std::string Path(const char* name) { return std::string(kRootDir) + "/" + name; }
const std::string kSkanMarker = Path("skan_registered");
const std::string kReferrerSent = Path("install_referrer_sent");
const std::string kAttFile = Path("att_status");

std::optional<int> LoadAtt(IFileStore& f) {
  std::string s;
  if (!f.ReadAll(kAttFile, &s) || s.empty()) return std::nullopt;
  char* end = nullptr;
  const long v = std::strtol(s.c_str(), &end, 10);
  if (end == s.c_str() || v < 0 || v > 3) return std::nullopt;
  return static_cast<int>(v);
}
}  // namespace

const char* AttStatusToString(int status) {
  switch (status) {
    case 0: return "notDetermined";
    case 1: return "restricted";
    case 2: return "denied";
    case 3: return "authorized";
    default: return "unknown";
  }
}

Value Attribution::LaunchProperties(ConsentLevel consent) {
  Value props = Value::MakeObject();
  if (!CanTrack(consent)) return props;

  const int status = p_.AttStatus();
  if (status >= 0) {
    props.Set("att_status", AttStatusToString(status));
    if (status <= 3) files_.WriteAtomic(kAttFile, std::to_string(status));
    if (!files_.Exists(kSkanMarker) && p_.RegisterSkan()) {
      props.Set("skan_registered", true);
      files_.WriteAtomic(kSkanMarker, "1");
    }
  }
  if (!CanIdentify(consent)) return props;
  p_.Refresh();

  if (status == 3) {
    if (auto idfa = p_.Idfa(); idfa && !idfa->empty()) props.Set("idfa", *idfa);
  }
  if (auto g = p_.CachedGaid()) {
    // Never ship the raw ID under limit-ad-tracking, even from a stale cache; always say which it was.
    if (!g->limit_ad_tracking && !g->gaid.empty()) props.Set("gaid", g->gaid);
    props.Set("gaid_limit_ad_tracking", g->limit_ad_tracking);
  }
  return props;
}

std::optional<Value> Attribution::InstallReferrerProperties(ConsentLevel consent) {
  if (!CanIdentify(consent) || files_.Exists(kReferrerSent)) return std::nullopt;
  auto ref = p_.InstallReferrer();
  if (!ref || ref->empty()) return std::nullopt;
  // If the marker write fails the event may repeat next launch: a duplicate beats never sending it.
  files_.WriteAtomic(kReferrerSent, "1");
  Value props = Value::MakeObject();
  props.Set("install_referrer", *ref);
  return props;
}

std::optional<Value> Attribution::TrackingChange(ConsentLevel consent, std::optional<int> known_status) {
  if (!CanTrack(consent)) return std::nullopt;
  int now = known_status.value_or(p_.AttStatus());
  if (now < 0 || now > 3) return std::nullopt;
  const std::optional<int> before = LoadAtt(files_);
  if (before == now) return std::nullopt;
  files_.WriteAtomic(kAttFile, std::to_string(now));
  if (!before) return std::nullopt;  // baseline; game_launch already reports the initial state

  Value props = Value::MakeObject();
  props.Set("previous_status", AttStatusToString(*before)).Set("new_status", AttStatusToString(now));
  if (now == 3 && CanIdentify(consent)) {
    if (auto idfa = p_.Idfa(); idfa && !idfa->empty()) props.Set("idfa", *idfa);
  }
  return props;
}

Result Attribution::UpdateSkan(ConsentLevel consent, int fine, SkanCoarse coarse, bool lock_window) {
  if (fine < 0 || fine > 63) return Result::Fail("SKAdNetwork conversion value must be 0 to 63");
  if (lock_window && coarse == SkanCoarse::kNone) return Result::Fail("locking the SKAdNetwork window needs a coarse value");
  if (CanTrack(consent)) p_.UpdateSkan(fine, coarse, lock_window);
  return Result::Ok();
}

std::size_t Attribution::SetSkanRules(std::vector<SkanRule> rules) {
  const std::size_t before = rules.size();
  rules.erase(std::remove_if(rules.begin(), rules.end(),
                             [](const SkanRule& r) {
                               return r.event.empty() || r.fine < 0 || r.fine > 63 || (r.lock_window && r.coarse == SkanCoarse::kNone);
                             }),
              rules.end());
  rules_ = std::move(rules);
  return before - rules_.size();
}

void Attribution::OnEvent(ConsentLevel consent, const std::string& name, const Value& props) {
  if (!CanTrack(consent)) return;
  for (const SkanRule& r : rules_) {
    if (r.event != name) continue;
    if (r.min_value > 0) {
      const Value* v = props.Find("value");
      if (!v) continue;
      double amount = 0;
      if (const double* d = v->AsDouble()) amount = *d;
      else if (const std::int64_t* i = v->AsInt()) amount = static_cast<double>(*i);
      else if (const std::string* s = v->AsString()) amount = std::strtod(s->c_str(), nullptr);
      if (amount < r.min_value) continue;
    }
    p_.UpdateSkan(r.fine, r.coarse, r.lock_window);
  }
}

void Attribution::OnConsentChanged(ConsentLevel level) {
  if (level != ConsentLevel::kFull) p_.ClearAdIds();
  // ATT status is state, not an identifier: kept until None. The referrer-sent marker is kept so the
  // event is not sent again after consent returns.
  if (level == ConsentLevel::kNone) files_.Remove(kAttFile);
}

}  // namespace imtbl::audience
