#pragma once

// Where the game was installed from, for the distribution_platform launch property. The Unity SDK sends the same
// values. An explicit setting always wins over detection.
#include <string>
#include <vector>

namespace imtbl::audience {

// "epic" when the Epic Games Store launcher started the game: it injects -EpicPortal, -epicapp= and -epicenv=
// into every game it launches, whether or not the game uses EOS. Empty otherwise. Case-insensitive.
std::string DetectEpicFromCommandLine(const std::vector<std::string>& args);

// Detected value or empty: Epic wins over Steam when both signals are present (as in Unity).
std::string PickDistributionPlatform(bool steam_running, const std::vector<std::string>& args);

}  // namespace imtbl::audience
