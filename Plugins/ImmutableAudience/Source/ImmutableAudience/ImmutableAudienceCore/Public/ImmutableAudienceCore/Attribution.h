#pragma once

// Mobile attribution. The platform layer supplies raw values through IAttributionProvider; every consent rule lives
// here, tested without a device: att_status and skan_registered at Anonymous and Full, idfa, gaid and
// install_referrer_received at Full only (idfa only while ATT is "authorized"). Below Full the provider is never asked.
// The advertising ID is read in the launch that sends it and never taken from an earlier one.
#include <optional>
#include <set>
#include <string>

#include "ImmutableAudienceCore/Ports.h"
#include "ImmutableAudienceCore/Types.h"
#include "ImmutableAudienceCore/Value.h"

namespace imtbl::audience {

struct GaidInfo {
  std::string gaid;
  bool limit_ad_tracking = false;
};

// Where this launch's advertising ID read stands. The all-zeros ID counts as limit-ad-tracking.
struct GaidRead {
  bool pending = false;          // still running: ask again later
  std::optional<GaidInfo> info;  // set when the read finished and the platform answered; empty when it failed

  static GaidRead Pending() {
    GaidRead r;
    r.pending = true;
    return r;
  }
  static GaidRead Done(std::optional<GaidInfo> info = std::nullopt) {
    GaidRead r;
    r.info = std::move(info);
    return r;
  }
};

class IAttributionProvider {
 public:
  virtual ~IAttributionProvider() = default;
  // Apple's ATTrackingManagerAuthorizationStatus: 0 notDetermined, 1 restricted, 2 denied, 3 authorized.
  // -1 when the platform has no ATT (everything but iOS).
  virtual int AttStatus() = 0;
  // Only called at Full with ATT authorized. Empty for the all-zeros IDFA.
  virtual std::optional<std::string> Idfa() = 0;
  // The advertising ID read started by Refresh. Platforms with no advertising ID answer Done() with nothing. Only
  // called at Full and never while the erase marker lists it.
  virtual GaidRead ReadGaid() = 0;
  // Cached Play Install Referrer string; only called at Full and never while the erase marker lists it.
  virtual std::optional<std::string> InstallReferrer() = 0;
  // Registers SKAdNetwork. True if it registered now. Called at most once per install.
  virtual bool RegisterSkan() = 0;
  // Called at Init when consent is Full: starts reading the advertising ID and install referrer. The ID is read for
  // this launch; the referrer is cached for the next one.
  virtual void Refresh() {}
};

// The advertising ID and install referrer the platform layer keeps. Only the referrer is still cached on disk; the
// advertising ID name stays so a file an earlier build wrote is deleted. This is not part of the provider, because
// a build with mobile attribution switched off has no provider and still has to delete what an earlier build cached.
class IAdIdStore {
 public:
  virtual ~IAdIdStore() = default;
  // Deletes the named files (names from AdIdFileNames). Those still there afterwards go in survivors; a name with no
  // file counts as deleted. A read that is still running must not keep or write its result afterwards.
  virtual void Delete(const std::set<std::string>& names, std::set<std::string>* survivors) = 0;
};

const char* AttStatusToString(int status);

class Attribution {
 public:
  Attribution(IFileStore& files, IAttributionProvider& provider) : files_(files), p_(provider) {}

  // Merged into game_launch, without the advertising ID. Registers SKAdNetwork the first time, records the ATT
  // baseline and, at Full, starts the advertising ID read.
  Value LaunchProperties(ConsentLevel consent);
  // True when game_launch may carry the advertising ID: consent is Full and the erase marker does not list it.
  bool GaidWanted(ConsentLevel consent);
  bool GaidReadPending() { return p_.ReadGaid().pending; }
  // Adds gaid (not when limited or empty) and gaid_limit_ad_tracking, only when the read finished and consent is Full.
  void AddGaid(Value* props, ConsentLevel consent);
  // Properties of install_referrer_received, once per install; empty when there is nothing to send.
  std::optional<Value> InstallReferrerProperties(ConsentLevel consent);
  // Properties of tracking_authorization_changed when the status differs from the last one seen.
  // The first observation sets the baseline and reports nothing.
  std::optional<Value> TrackingChange(ConsentLevel consent, std::optional<int> known_status = std::nullopt);
  void OnConsentChanged(ConsentLevel level);
  // Deletes the flag files this class keeps. For an erase, and independent of any provider.
  static void EraseFlags(IFileStore& files);

 private:
  IFileStore& files_;
  IAttributionProvider& p_;
};

}  // namespace imtbl::audience
