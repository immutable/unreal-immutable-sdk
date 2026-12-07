#pragma once

// Mobile attribution, with the same wire contract as the Unity SDK so the pipeline reads both alike.
// The platform layer supplies raw values through IAttributionProvider; every consent rule lives here,
// where it is tested without a device:
//   - att_status and skan_registered: Anonymous and Full.
//   - idfa, gaid, install_referrer_received: Full only, and idfa only while ATT is "authorized".
//   - below Full the provider is never asked for an advertising ID.
#include <optional>
#include <string>
#include <vector>

#include "ImmutableAudienceCore/Ports.h"
#include "ImmutableAudienceCore/Types.h"
#include "ImmutableAudienceCore/Value.h"

namespace imtbl::audience {

struct GaidInfo {
  std::string gaid;
  bool limit_ad_tracking = false;
};

class IAttributionProvider {
 public:
  virtual ~IAttributionProvider() = default;
  // Apple's ATTrackingManagerAuthorizationStatus: 0 notDetermined, 1 restricted, 2 denied, 3 authorized.
  // -1 when the platform has no ATT (everything but iOS).
  virtual int AttStatus() = 0;
  // Only called at Full with ATT authorized. Empty for the all-zeros IDFA.
  virtual std::optional<std::string> Idfa() = 0;
  // Last advertising ID cached by the platform layer; only called at Full.
  virtual std::optional<GaidInfo> CachedGaid() = 0;
  // Cached Play Install Referrer string; only called at Full.
  virtual std::optional<std::string> InstallReferrer() = 0;
  // Registers SKAdNetwork. True if it registered now. Called at most once per install.
  virtual bool RegisterSkan() = 0;
  // Sends a conversion value to SKAdNetwork (fine 0-63; coarse and lock_window need iOS 16.1+, older systems send the
  // fine value only). True if the call was made. Defaults to false: only iOS has SKAdNetwork.
  virtual bool UpdateSkan(int fine, SkanCoarse coarse, bool lock_window) { (void)fine; (void)coarse; (void)lock_window; return false; }
  // Called at Init when consent is Full: start fetching values for the NEXT launch (they arrive too late for this one).
  virtual void Refresh() {}
  // Drop cached advertising IDs and the referrer (consent fell below Full).
  virtual void ClearAdIds() = 0;
};

const char* AttStatusToString(int status);

class Attribution {
 public:
  Attribution(IFileStore& files, IAttributionProvider& provider) : files_(files), p_(provider) {}

  // Merged into game_launch. Registers SKAdNetwork the first time and records the ATT baseline.
  Value LaunchProperties(ConsentLevel consent);
  // Properties of install_referrer_received, once per install; empty when there is nothing to send.
  std::optional<Value> InstallReferrerProperties(ConsentLevel consent);
  // Properties of tracking_authorization_changed when the status differs from the last one seen.
  // The first observation sets the baseline and reports nothing.
  std::optional<Value> TrackingChange(ConsentLevel consent, std::optional<int> known_status = std::nullopt);
  void OnConsentChanged(ConsentLevel level);
  // Updates the SKAdNetwork conversion value. Like registration it needs no identifier, so it works at Anonymous and
  // Full and does nothing at None. Rejects a fine value outside 0-63 and a window lock without a coarse value.
  Result UpdateSkan(ConsentLevel consent, int fine, SkanCoarse coarse, bool lock_window);
  // Rules that fire UpdateSkan from tracked events. Invalid ones (fine outside 0-63, a lock without a coarse value)
  // are dropped; returns how many were.
  std::size_t SetSkanRules(std::vector<SkanRule> rules);
  // Called for every event that is queued.
  void OnEvent(ConsentLevel consent, const std::string& name, const Value& props);

 private:
  IFileStore& files_;
  IAttributionProvider& p_;
  std::vector<SkanRule> rules_;
};

}  // namespace imtbl::audience
