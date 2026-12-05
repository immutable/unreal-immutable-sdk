#pragma once

// Predefined events with required-field validation. Names and property keys match the
// Unity SDK's TypedEvents.cs.
#include <optional>
#include <string>

#include "ImmutableAudienceCore/Types.h"
#include "ImmutableAudienceCore/Value.h"

namespace imtbl::audience {

struct Event {
  std::string name;
  Value properties = Value::MakeObject();
};

enum class ProgressionStatus { kStart, kComplete, kFail };
enum class ResourceFlow { kSource, kSink };
enum class AchievementType { kOnboarding, kProgression, kMastery, kSocial, kCollection };

struct ProgressionEvent {
  std::optional<ProgressionStatus> status;  // required
  std::string world, level, stage;
  std::optional<int> score;
  std::optional<double> duration_sec;
  Result Build(Event* out) const;
};

struct ResourceEvent {
  std::optional<ResourceFlow> flow;  // required
  std::string currency;              // required
  std::optional<double> amount;      // required
  std::string item_type, item_id;
  Result Build(Event* out) const;
};

struct PurchaseEvent {
  std::string currency;  // required
  std::string value;     // required, a decimal string such as "9.99"
  std::string item_id, item_name, transaction_id;
  std::optional<int> quantity;
  // Optional store proof for server-side revenue validation (docs/revenue-validation.md). Field names are
  // pending backend confirmation. `store` must be one of kPurchaseStores; the two proof IDs are sent at Full
  // consent only.
  std::string store, product_id, environment;
  std::string original_transaction_id, purchase_token;
  Result Build(Event* out) const;
};

struct AchievementUnlockedEvent {
  std::string achievement_id;    // required
  std::string achievement_name;  // required
  std::optional<AchievementType> achievement_type;
  Result Build(Event* out) const;
};

struct MilestoneReachedEvent {
  std::string name;  // required
  Result Build(Event* out) const;
};

// Required property names for reserved event names (used to validate the string overload).
// Returns nullptr for names that are not reserved.
const char* const* ReservedRequiredProperties(const std::string& event_name, std::size_t* count);

}  // namespace imtbl::audience
