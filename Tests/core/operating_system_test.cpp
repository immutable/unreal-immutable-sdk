// The userAgent text per platform, from fixed inputs shaped like what the engine returns. The Unity strings in the
// comments are the ones the backend's own user agent test lists.
#include "ImmutableAudienceCore/OperatingSystem.h"
#include "check.h"

namespace {
using imtbl::audience::OperatingSystemText;
using imtbl::audience::OsKind;
using imtbl::audience::OsReport;
using imtbl::audience::TimeZoneFromLocaltimeLink;
using imtbl::audience::UsableTimeZone;

OsReport Report(OsKind kind, const char* label, const char* version) {
  OsReport r;
  r.kind = kind;
  r.label = label;
  r.version = version;
  return r;
}
}  // namespace

TEST(os_text_mac) {
  // Unity: "Mac OS X 26.6.2". The engine's own label ("macOS 15.7.4") reads as Other to the backend.
  CHECK_EQ(OperatingSystemText(Report(OsKind::kMac, "macOS 26.6.2", "26.6.2")), "Mac OS X 26.6.2");
  CHECK_EQ(OperatingSystemText(Report(OsKind::kMac, "macOS 15.7.4", "15.7.4")), "Mac OS X 15.7.4");
  CHECK_EQ(OperatingSystemText(Report(OsKind::kMac, "macOS ", "")), "");
}

TEST(os_text_windows) {
  // Unity: "Windows 11  (10.0.26200) 64bit", with two spaces.
  CHECK_EQ(OperatingSystemText(Report(OsKind::kWindows, "Windows 11 (25H2) [10.0.26200.6899]", "10.0.26200.1.768.64bit")),
           "Windows 11  (10.0.26200) 64bit");
  CHECK_EQ(OperatingSystemText(Report(OsKind::kWindows, "Windows 10 (22H2) [10.0.19045.5555]", "10.0.19045.1.256.64bit")),
           "Windows 10  (10.0.19045) 64bit");
  // No DisplayVersion or ReleaseId in the registry.
  CHECK_EQ(OperatingSystemText(Report(OsKind::kWindows, "Windows 11 [10.0.26200.UNKNOWN]", "10.0.26200.1.768.64bit")),
           "Windows 11  (10.0.26200) 64bit");
  CHECK_EQ(OperatingSystemText(Report(OsKind::kWindows, "Windows 10 (22H2) [10.0.19045.5555]", "10.0.19045.1.256.32bit")),
           "Windows 10  (10.0.19045) 32bit");
  CHECK_EQ(OperatingSystemText(Report(OsKind::kWindows, "Windows Server 2022 (21H2) [10.0.20348.1]", "10.0.20348.3.272.64bit")),
           "Windows Server 2022  (10.0.20348) 64bit");
}

TEST(os_text_windows_with_missing_parts) {
  CHECK_EQ(OperatingSystemText(Report(OsKind::kWindows, "Windows 11 (25H2) [10.0.26200.6899]", "")), "Windows 11");
  CHECK_EQ(OperatingSystemText(Report(OsKind::kWindows, "Windows 11", "10.0.x.1.768.64bit")), "Windows 11");
  CHECK_EQ(OperatingSystemText(Report(OsKind::kWindows, "Windows 11", "10.0.26200")), "Windows 11  (10.0.26200)");
  CHECK_EQ(OperatingSystemText(Report(OsKind::kWindows, "", "10.0.26200.1.768.64bit")), "");
}

TEST(os_text_ios) {
  // Unity: "iOS 26.6.2" and "iPadOS 26.6.1".
  CHECK_EQ(OperatingSystemText(Report(OsKind::kIos, "IOS", "26.6.2")), "iOS 26.6.2");
  OsReport ipad = Report(OsKind::kIos, "IOS", "26.6.1");
  ipad.is_ipad = true;
  CHECK_EQ(OperatingSystemText(ipad), "iPadOS 26.6.1");
  CHECK_EQ(OperatingSystemText(Report(OsKind::kIos, "IOS", "")), "");
}

TEST(os_text_android) {
  // Unity: "Android OS 17 / API-37 (CP3A.260905.009/16091614)". The engine has Build.DISPLAY, not ID and INCREMENTAL.
  OsReport r = Report(OsKind::kAndroid, "Android", "17");
  r.android_api_level = 37;
  r.android_build = "CP3A.260905.009";
  CHECK_EQ(OperatingSystemText(r), "Android OS 17 / API-37 (CP3A.260905.009)");
  r.android_build.clear();
  CHECK_EQ(OperatingSystemText(r), "Android OS 17 / API-37");
  r.android_api_level = 0;
  CHECK_EQ(OperatingSystemText(r), "Android OS 17");
  r.version.clear();
  CHECK_EQ(OperatingSystemText(r), "");
}

TEST(os_text_linux_is_the_distro_name) {
  CHECK_EQ(OperatingSystemText(Report(OsKind::kLinux, "Ubuntu 22.04.4 LTS", "ubuntu22.04")), "Ubuntu 22.04.4 LTS");
  CHECK_EQ(OperatingSystemText(Report(OsKind::kLinux, "Debian GNU/Linux 12 (bookworm)", "debian12")), "Debian GNU/Linux 12 (bookworm)");
  // The engine's placeholder when it cannot read /etc/os-release, with and without its ChromiumOS suffix.
  CHECK_EQ(OperatingSystemText(Report(OsKind::kLinux, "GenericLinuxVersion", "")), "");
  CHECK_EQ(OperatingSystemText(Report(OsKind::kLinux, "GenericLinuxVersion ChromiumOS", "")), "");
}

TEST(os_text_other_platforms_send_the_engine_label) {
  CHECK_EQ(OperatingSystemText(Report(OsKind::kOther, "Console OS 4.1", "4.1")), "Console OS 4.1");
  CHECK_EQ(OperatingSystemText(Report(OsKind::kOther, "GenericOSVersionLabel", "")), "");
}

TEST(time_zone_must_be_an_id) {
  CHECK_EQ(UsableTimeZone("Pacific/Auckland"), "Pacific/Auckland");
  CHECK_EQ(UsableTimeZone("America/Argentina/Buenos_Aires"), "America/Argentina/Buenos_Aires");
  CHECK_EQ(UsableTimeZone("Etc/GMT+10"), "Etc/GMT+10");
  CHECK_EQ(UsableTimeZone("Etc/UTC"), "Etc/UTC");
  CHECK_EQ(UsableTimeZone("UTC"), "UTC");
  CHECK_EQ(UsableTimeZone("GMT"), "GMT");
  // What ICU prints when it has no id: unknown, an abbreviation (Mac), an offset, the pattern itself, a date.
  CHECK_EQ(UsableTimeZone("unk"), "");
  CHECK_EQ(UsableTimeZone("Etc/Unknown"), "");
  CHECK_EQ(UsableTimeZone("AEST"), "");
  CHECK_EQ(UsableTimeZone("GMT+05:30"), "");
  CHECK_EQ(UsableTimeZone("VV"), "");
  CHECK_EQ(UsableTimeZone("Dec 9, 2026, 3:04:05 PM"), "");
  CHECK_EQ(UsableTimeZone(""), "");
  CHECK_EQ(UsableTimeZone(std::string(65, 'a') + "/b"), "");
}

TEST(time_zone_from_the_localtime_link) {
  CHECK_EQ(TimeZoneFromLocaltimeLink("/var/db/timezone/zoneinfo/Australia/Sydney"), "Australia/Sydney");
  CHECK_EQ(TimeZoneFromLocaltimeLink("/usr/share/zoneinfo/Etc/UTC"), "Etc/UTC");
  CHECK_EQ(TimeZoneFromLocaltimeLink("../usr/share/zoneinfo/UTC"), "UTC");
  CHECK_EQ(TimeZoneFromLocaltimeLink("/etc/localtime"), "");
  CHECK_EQ(TimeZoneFromLocaltimeLink("/usr/share/zoneinfo/"), "");
}
