#include "ImmutableAudienceCore/MessageBuilder.h"

#include <cstdint>
#include <cstdio>

#include "ImmutableAudienceCore/Constants.h"

namespace imtbl::audience {
namespace {

void AddIfPresent(Value& msg, const char* key, const std::string& v) {
  if (!v.empty()) msg.Set(key, Truncate(v, kMaxFieldLength));
}

Value BuildBase(const BuilderEnv& env, const char* type, const std::string& consent_level,
                std::optional<std::chrono::system_clock::time_point> timestamp = std::nullopt) {
  Value ctx = Value::MakeObject();
  ctx.Set("library", kLibraryName).Set("libraryVersion", Truncate(env.library_version, kMaxFieldLength));
  Value msg = Value::MakeObject();
  msg.Set("type", type)
      .Set("messageId", env.ids.NewId())
      .Set("eventTimestamp", FormatTimestamp(timestamp ? *timestamp : env.clock.NowUtc()))
      .Set("context", std::move(ctx))
      .Set("surface", kSurface)
      .Set("consentLevel", consent_level);
  if (env.test_mode) msg.Set("test", true);
  return msg;
}

}  // namespace

std::string FormatTimestamp(std::chrono::system_clock::time_point t) {
  using namespace std::chrono;
  const auto since = t.time_since_epoch();
  std::int64_t ticks = duration_cast<duration<std::int64_t, std::ratio<1, 10000000>>>(since).count();
  std::int64_t secs = ticks / 10000000;
  std::int64_t frac = ticks % 10000000;
  if (frac < 0) { frac += 10000000; --secs; }
  std::int64_t days = secs / 86400;
  std::int64_t rem = secs % 86400;
  if (rem < 0) { rem += 86400; --days; }
  // days -> civil date (Howard Hinnant's algorithm).
  days += 719468;
  const std::int64_t era = (days >= 0 ? days : days - 146096) / 146097;
  const std::int64_t doe = days - era * 146097;
  const std::int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const std::int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const std::int64_t mp = (5 * doy + 2) / 153;
  const int d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  const int m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  const std::int64_t y = yoe + era * 400 + (m <= 2);
  char buf[48];
  std::snprintf(buf, sizeof buf, "%04lld-%02d-%02dT%02d:%02d:%02d.%07lldZ", static_cast<long long>(y), m, d,
                static_cast<int>(rem / 3600), static_cast<int>(rem % 3600 / 60), static_cast<int>(rem % 60),
                static_cast<long long>(frac));
  return buf;
}

Value BuildTrack(const BuilderEnv& env, const std::string& event_name, const Identity& who,
                 const std::string& consent_level, const Value& properties,
                 std::optional<std::chrono::system_clock::time_point> timestamp) {
  Value msg = BuildBase(env, "track", consent_level, timestamp);
  msg.Set("eventName", Truncate(event_name, kMaxFieldLength));
  AddIfPresent(msg, "anonymousId", who.anonymous_id);
  AddIfPresent(msg, "userId", who.user_id);
  AddIfPresent(msg, "identityType", who.identity_type);
  AddIfPresent(msg, "deviceId", who.device_id);
  if (properties.IsNonEmptyObject()) msg.Set("properties", properties.WithTruncatedStrings(kMaxFieldLength));
  AddIfPresent(msg, "sessionId", who.session_id);
  return msg;
}

Value BuildIdentify(const BuilderEnv& env, const Identity& who, const std::string& consent_level,
                    const Value& traits) {
  Value msg = BuildBase(env, "identify", consent_level);
  AddIfPresent(msg, "anonymousId", who.anonymous_id);
  AddIfPresent(msg, "userId", who.user_id);
  AddIfPresent(msg, "deviceId", who.device_id);
  msg.Set("identityType", Truncate(who.identity_type, kMaxFieldLength));
  if (traits.IsNonEmptyObject()) msg.Set("traits", traits.WithTruncatedStrings(kMaxFieldLength));
  AddIfPresent(msg, "sessionId", who.session_id);
  return msg;
}

Value BuildAlias(const BuilderEnv& env, const std::string& from_id, const std::string& from_type,
                 const std::string& to_id, const std::string& to_type, const Identity& who,
                 const std::string& consent_level) {
  Value msg = BuildBase(env, "alias", consent_level);
  msg.Set("fromId", Truncate(from_id, kMaxFieldLength))
      .Set("fromType", Truncate(from_type, kMaxFieldLength))
      .Set("toId", Truncate(to_id, kMaxFieldLength))
      .Set("toType", Truncate(to_type, kMaxFieldLength));
  AddIfPresent(msg, "anonymousId", who.anonymous_id);
  AddIfPresent(msg, "deviceId", who.device_id);
  AddIfPresent(msg, "sessionId", who.session_id);
  return msg;
}

}  // namespace imtbl::audience
