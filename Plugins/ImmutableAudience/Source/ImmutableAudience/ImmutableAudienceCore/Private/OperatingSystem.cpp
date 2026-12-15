#include "ImmutableAudienceCore/OperatingSystem.h"

#include <vector>

#include "Strings.h"

namespace imtbl::audience {
namespace {
std::vector<std::string> Split(const std::string& s, char sep) {
  std::vector<std::string> parts(1);
  for (char c : s) {
    if (c == sep) {
      parts.emplace_back();
    } else {
      parts.back() += c;
    }
  }
  return parts;
}

bool IsNumber(const std::string& s) {
  if (s.empty()) return false;
  for (char c : s) {
    if (c < '0' || c > '9') return false;
  }
  return true;
}

// The engine's label is "Windows 11 (25H2) [10.0.26200.6899]"; the text sent starts with "Windows 11".
// The version is "10.0.26200.1.768.64bit": major, minor, build, product type, suite mask, architecture.
std::string Windows(const OsReport& os) {
  const std::string name = Trim(os.label.substr(0, os.label.find_first_of("([")));
  if (name.empty()) return std::string();
  const std::vector<std::string> v = Split(os.version, '.');
  if (v.size() < 3 || !IsNumber(v[0]) || !IsNumber(v[1]) || !IsNumber(v[2])) return name;
  std::string out = name + "  (" + v[0] + "." + v[1] + "." + v[2] + ")";
  const std::string& arch = v.back();
  if (arch == "64bit" || arch == "32bit") out += " " + arch;
  return out;
}

// The engine's placeholders start with "Generic" (GenericLinuxVersion, GenericOSVersionLabel).
std::string EngineLabel(const OsReport& os) {
  const std::string label = Trim(os.label);
  return label.rfind("Generic", 0) == 0 ? std::string() : label;
}

std::string Android(const OsReport& os) {
  if (os.version.empty()) return std::string();
  std::string out = "Android OS " + os.version;
  if (os.android_api_level > 0) out += " / API-" + std::to_string(os.android_api_level);
  if (!os.android_build.empty()) out += " (" + os.android_build + ")";
  return out;
}
}  // namespace

std::string OperatingSystemText(const OsReport& os) {
  switch (os.kind) {
    case OsKind::kWindows:
      return Windows(os);
    case OsKind::kMac:
      return os.version.empty() ? std::string() : "Mac OS X " + os.version;
    case OsKind::kIos:
      return os.version.empty() ? std::string() : (os.is_ipad ? "iPadOS " : "iOS ") + os.version;
    case OsKind::kAndroid:
      return Android(os);
    case OsKind::kLinux:
    case OsKind::kOther:
      return EngineLabel(os);
  }
  return std::string();
}

std::string UsableTimeZone(const std::string& zone) {
  const std::string id = Trim(zone);
  if (id.empty() || id.size() > 64 || id == "Etc/Unknown") return std::string();
  for (char c : id) {
    const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    if (!plain && c != '_' && c != '+' && c != '-' && c != '/') return std::string();
  }
  return id == "UTC" || id == "GMT" || id.find('/') != std::string::npos ? id : std::string();
}

std::string TimeZoneFromLocaltimeLink(const std::string& link) {
  const std::string marker = "zoneinfo/";
  const std::size_t at = link.rfind(marker);
  return at == std::string::npos ? std::string() : UsableTimeZone(link.substr(at + marker.size()));
}

}  // namespace imtbl::audience
