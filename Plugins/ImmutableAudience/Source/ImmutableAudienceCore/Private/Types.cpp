#include "ImmutableAudienceCore/Types.h"

namespace imtbl::audience {

const char* ToString(ConsentLevel level) {
  switch (level) {
    case ConsentLevel::kNone: return "none";
    case ConsentLevel::kAnonymous: return "anonymous";
    case ConsentLevel::kFull: return "full";
  }
  return "none";
}

const char* ToString(IdentityType type) {
  switch (type) {
    case IdentityType::kPassport: return "passport";
    case IdentityType::kSteam: return "steam";
    case IdentityType::kEpic: return "epic";
    case IdentityType::kGoogle: return "google";
    case IdentityType::kApple: return "apple";
    case IdentityType::kDiscord: return "discord";
    case IdentityType::kEmail: return "email";
    case IdentityType::kCustom: return "custom";
  }
  return "custom";
}

}  // namespace imtbl::audience
