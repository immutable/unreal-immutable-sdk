// The setup self-check and the status. Kept apart from Audience.cpp, which is the core.
#include "ImmutableAudienceCore/Audience.h"
#include "ImmutableAudienceCore/Constants.h"

namespace imtbl::audience {
namespace {

bool StartsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

}  // namespace

std::vector<std::string> Client::Diagnose(const Config& c) {
  std::vector<std::string> w;
  if (c.publishable_key.empty()) w.push_back("no publishable key: nothing is sent");
  if (!c.base_url.empty() && !StartsWith(c.base_url, "https://")) w.push_back("base url is not https: events and the key travel in clear text");
  if (c.consent == ConsentLevel::kFull) w.push_back("default consent is Full: only right if your legal basis allows it before the player chooses");
  if (c.flush_size > kMaxBatchSize) w.push_back("flush size is above " + std::to_string(kMaxBatchSize) + ", the server's batch limit");
  if (c.enable_mobile_attribution && !c.attribution) w.push_back("mobile attribution is on but this platform has no provider");
  return w;
}

Client::Status Client::GetStatus() {
  Status s;
  s.initialized = initialized_;
  s.consent = consent_;
  s.warnings = warnings_;
  if (initialized_) {
    s.queued_on_disk = queue_->DiskCount();
    s.consent_syncs_pending = consent_syncs_.size();
  }
  return s;
}

}  // namespace imtbl::audience
