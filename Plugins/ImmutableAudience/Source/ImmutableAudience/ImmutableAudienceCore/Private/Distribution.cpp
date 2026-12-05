#include "ImmutableAudienceCore/Distribution.h"

#include <cctype>

namespace imtbl::audience {
namespace {
std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
bool StartsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }
}  // namespace

std::string DetectEpicFromCommandLine(const std::vector<std::string>& args) {
  for (const std::string& raw : args) {
    const std::string a = Lower(raw);
    if (a == "-epicportal" || StartsWith(a, "-epicapp=") || StartsWith(a, "-epicenv=")) return "epic";
  }
  return std::string();
}

std::string PickDistributionPlatform(bool steam_running, const std::vector<std::string>& args) {
  const std::string epic = DetectEpicFromCommandLine(args);
  if (!epic.empty()) return epic;
  return steam_running ? "steam" : std::string();
}

}  // namespace imtbl::audience
