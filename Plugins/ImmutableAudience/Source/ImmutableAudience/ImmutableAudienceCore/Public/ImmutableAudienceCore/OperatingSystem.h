#pragma once

// The text for context.userAgent. The backend reads the operating system family from it, and the Unity SDK puts
// SystemInfo.operatingSystem there, so this rebuilds that text from what Unreal reports. Nothing here calls the
// engine: the caller reads the values and passes them in.
#include <string>

namespace imtbl::audience {

enum class OsKind { kWindows, kMac, kIos, kAndroid, kLinux, kOther };

struct OsReport {
  OsKind kind = OsKind::kOther;
  std::string label;    // the first value of FPlatformMisc::GetOSVersions
  std::string version;  // FPlatformMisc::GetOSVersion
  bool is_ipad = false;
  int android_api_level = 0;       // 0 when unknown
  std::string android_build;       // Build.DISPLAY
};

// What Unity's SystemInfo.operatingSystem says on the same machine, or empty when there is too little to say it.
// Other platforms get the engine's own label.
std::string OperatingSystemText(const OsReport& os);

// The zone to send, or empty. Only an IANA id, "UTC" or "GMT" passes: when ICU has no id it prints an abbreviation
// ("AEST" on Mac), "unk", or a date string.
std::string UsableTimeZone(const std::string& zone);

// The zone in the target of the /etc/localtime link ("/var/db/timezone/zoneinfo/Australia/Sydney"), or empty.
std::string TimeZoneFromLocaltimeLink(const std::string& link);

}  // namespace imtbl::audience
