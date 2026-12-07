#include "ImmutableAudienceCore/TypedEvents.h"

namespace imtbl::audience {
namespace {

const char* Str(ProgressionStatus s) {
  switch (s) {
    case ProgressionStatus::kStart: return "start";
    case ProgressionStatus::kComplete: return "complete";
    case ProgressionStatus::kFail: return "fail";
  }
  return "start";
}
const char* Str(ResourceFlow f) { return f == ResourceFlow::kSource ? "source" : "sink"; }
const char* Str(AchievementType t) {
  switch (t) {
    case AchievementType::kOnboarding: return "onboarding";
    case AchievementType::kProgression: return "progression";
    case AchievementType::kMastery: return "mastery";
    case AchievementType::kSocial: return "social";
    case AchievementType::kCollection: return "collection";
  }
  return "onboarding";
}

void SetIf(Value& v, const char* key, const std::string& s) {
  if (!s.empty()) v.Set(key, s);
}

const char* const kPurchase[] = {"currency", "value"};
const char* const kProgression[] = {"status"};
const char* const kResource[] = {"flow", "currency", "amount"};
const char* const kAchievement[] = {"achievement_id", "achievement_name"};
// "milestone_name", not "name": the backend reads a bare "name" property as the player's name.
const char* const kMilestone[] = {"milestone_name"};

}  // namespace

Result ProgressionEvent::Build(Event* out) const {
  if (!status) return Result::Fail("Progression.status is required");
  Event e{"progression"};
  e.properties.Set("status", Str(*status));
  SetIf(e.properties, "world", world);
  SetIf(e.properties, "level", level);
  SetIf(e.properties, "stage", stage);
  if (score) e.properties.Set("score", *score);
  if (duration_sec) e.properties.Set("duration_sec", *duration_sec);
  *out = std::move(e);
  return Result::Ok();
}

Result ResourceEvent::Build(Event* out) const {
  if (!flow) return Result::Fail("Resource.flow is required");
  if (currency.empty()) return Result::Fail("Resource.currency is required");
  if (!amount) return Result::Fail("Resource.amount is required");
  Event e{"resource"};
  e.properties.Set("flow", Str(*flow)).Set("currency", currency).Set("amount", *amount);
  SetIf(e.properties, "item_type", item_type);
  SetIf(e.properties, "item_id", item_id);
  *out = std::move(e);
  return Result::Ok();
}

Result PurchaseEvent::Build(Event* out) const {
  if (currency.empty()) return Result::Fail("Purchase.currency is required");
  if (value.empty()) return Result::Fail("Purchase.value is required");
  Event e{"purchase"};
  e.properties.Set("currency", currency).Set("value", value);
  SetIf(e.properties, "item_id", item_id);
  SetIf(e.properties, "item_name", item_name);
  if (quantity) e.properties.Set("quantity", *quantity);
  SetIf(e.properties, "transaction_id", transaction_id);
  if (!store.empty()) {
    if (store != "apple" && store != "google" && store != "steam" && store != "epic") {
      return Result::Fail("Purchase.store must be one of apple, google, steam, epic");
    }
    e.properties.Set("store", store);
  }
  SetIf(e.properties, "product_id", product_id);
  SetIf(e.properties, "environment", environment);
  SetIf(e.properties, "original_transaction_id", original_transaction_id);
  SetIf(e.properties, "purchase_token", purchase_token);
  *out = std::move(e);
  return Result::Ok();
}

Result AchievementUnlockedEvent::Build(Event* out) const {
  if (achievement_id.empty()) return Result::Fail("AchievementUnlocked.achievement_id is required");
  if (achievement_name.empty()) return Result::Fail("AchievementUnlocked.achievement_name is required");
  Event e{"achievement_unlocked"};
  e.properties.Set("achievement_id", achievement_id).Set("achievement_name", achievement_name);
  if (achievement_type) e.properties.Set("achievement_type", Str(*achievement_type));
  *out = std::move(e);
  return Result::Ok();
}

Result MilestoneReachedEvent::Build(Event* out) const {
  if (name.empty()) return Result::Fail("MilestoneReached.name must not be empty");
  Event e{"milestone_reached"};
  e.properties.Set("milestone_name", name);
  *out = std::move(e);
  return Result::Ok();
}

const char* const* ReservedRequiredProperties(const std::string& n, std::size_t* count) {
  if (n == "purchase") { *count = 2; return kPurchase; }
  if (n == "progression") { *count = 1; return kProgression; }
  if (n == "resource") { *count = 3; return kResource; }
  if (n == "achievement_unlocked") { *count = 2; return kAchievement; }
  if (n == "milestone_reached") { *count = 1; return kMilestone; }
  *count = 0;
  return nullptr;
}

}  // namespace imtbl::audience
