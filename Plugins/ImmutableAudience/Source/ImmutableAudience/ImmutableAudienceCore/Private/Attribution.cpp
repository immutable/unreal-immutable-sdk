#include "ImmutableAudienceCore/Attribution.h"

#include <cstdlib>

#include "ImmutableAudienceCore/EraseMarker.h"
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

// Android returns this after the player deletes the ID or turns off personalised ads.
bool IsZeroId(const std::string& id) {
  return !id.empty() && id.find_first_not_of("0-") == std::string::npos;
}

// A file the erase marker lists may still hold an ID the player asked to have deleted, so it is never read.
bool Listed(IFileStore& files, const char* name) {
  const std::optional<EraseMarker> marker = EraseMarkerStore(files).Load();
  return marker && marker->HidesAdIdFile(name);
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
  return props;
}

bool Attribution::GaidWanted(ConsentLevel consent) { return CanIdentify(consent) && !Listed(files_, "gaid"); }

void Attribution::AddGaid(Value* props, ConsentLevel consent) {
  if (!CanIdentify(consent)) return;
  const GaidRead read = p_.ReadGaid();
  if (read.pending || !read.info) return;
  // Under limit-ad-tracking the raw ID never ships; always say which it was.
  const bool limited = read.info->limit_ad_tracking || IsZeroId(read.info->gaid);
  if (!limited && !read.info->gaid.empty()) props->Set("gaid", read.info->gaid);
  props->Set("gaid_limit_ad_tracking", limited);
}

std::optional<Value> Attribution::InstallReferrerProperties(ConsentLevel consent) {
  if (!CanIdentify(consent) || files_.Exists(kReferrerSent)) return std::nullopt;
  if (Listed(files_, "install_referrer")) return std::nullopt;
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

void Attribution::OnConsentChanged(ConsentLevel level) {
  // ATT status is state, not an identifier: kept until None. The referrer-sent marker is kept so the
  // event is not sent again after consent returns. The cached ad IDs are deleted by the client, through IAdIdStore.
  if (level == ConsentLevel::kNone) files_.Remove(kAttFile);
}

void Attribution::EraseFlags(IFileStore& files) {
  files.Remove(kAttFile);
  files.Remove(kSkanMarker);
  files.Remove(kReferrerSent);
}

}  // namespace imtbl::audience
