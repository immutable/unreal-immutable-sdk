#pragma once

// Campaign data from a link that opened the app. Only an allow-list of parameters is ever read:
// never the whole URL, because a deep link can carry secrets (the Passport sign-in redirect holds an
// authorization code). UTM parameters need Anonymous; ad-network click IDs identify a person's click,
// so they need Full.
#include <optional>
#include <string>
#include <vector>

#include "ImmutableAudienceCore/Types.h"
#include "ImmutableAudienceCore/Value.h"

namespace imtbl::audience {

// Null when the URL carries no allowed parameter, or consent does not permit tracking.
std::optional<Value> DeepLinkProperties(const std::string& url, ConsentLevel consent);

// Desktop launchers and shortcuts pass campaign data as `-utm_source=x` style arguments. Returns a
// `launch://args?...` URL holding only the allow-listed arguments (consent is applied later by
// DeepLinkProperties), or empty when there are none. Everything else on the command line is dropped,
// since it can hold secrets.
std::string LaunchArgsAsUrl(const std::vector<std::string>& args);

}  // namespace imtbl::audience
