#pragma once

// Campaign data from a link that opened the app. Only an allow-list of parameters is ever read:
// never the whole URL, because a deep link can carry secrets (the Passport sign-in redirect holds an
// authorization code). UTM parameters need Anonymous; ad-network click IDs identify a person's click,
// so they need Full.
#include <optional>
#include <string>

#include "ImmutableAudienceCore/Types.h"
#include "ImmutableAudienceCore/Value.h"

namespace imtbl::audience {

// Null when the URL carries no allowed parameter, or consent does not permit tracking.
std::optional<Value> DeepLinkProperties(const std::string& url, ConsentLevel consent);

}  // namespace imtbl::audience
