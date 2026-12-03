#include <fstream>
#include <sstream>

#include "ImmutableAudienceCore/MessageBuilder.h"
#include "check.h"

using namespace imtbl::audience;

namespace {

class FixedClock : public IClock {
 public:
  std::chrono::system_clock::time_point NowUtc() const override {
    // 2026-01-02T03:04:05Z plus 1234560 ticks of 100 ns.
    return std::chrono::system_clock::time_point(
        std::chrono::seconds(1767323045) +
        std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::nanoseconds(123456000)));
  }
};

class FixedIds : public IIdGenerator {
 public:
  std::string NewId() override { return "00000000-0000-4000-8000-000000000001"; }
};

std::string Fixture(const std::string& name) {
  std::ifstream f(std::string(FIXTURES_DIR) + "/" + name);
  std::stringstream ss;
  ss << f.rdbuf();
  std::string s = ss.str();
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
  return s;
}

Identity FullIdentity() {
  Identity who;
  who.anonymous_id = "anon-1";
  who.user_id = "user-1";
  who.identity_type = "steam";
  who.device_id = "dev-1";
  who.session_id = "sess-1";
  return who;
}

}  // namespace

TEST(track_full_matches_golden) {
  FixedClock clock;
  FixedIds ids;
  BuilderEnv env{clock, ids, "0.1.0", false};
  Value props = Value::MakeObject();
  props.Set("level", 3).Set("won", true).Set("mode", "hard");
  CHECK_EQ(BuildTrack(env, "level_complete", FullIdentity(), "full", props).ToJson(), Fixture("track_full.json"));
}

TEST(track_anonymous_test_mode_matches_golden) {
  FixedClock clock;
  FixedIds ids;
  BuilderEnv env{clock, ids, "0.1.0", true};
  Identity who;
  who.anonymous_id = "anon-1";
  CHECK_EQ(BuildTrack(env, "game_launch", who, "anonymous").ToJson(), Fixture("track_anonymous_test_mode.json"));
}

TEST(identify_matches_golden) {
  FixedClock clock;
  FixedIds ids;
  BuilderEnv env{clock, ids, "0.1.0", false};
  Value traits = Value::MakeObject();
  traits.Set("plan", "pro");
  CHECK_EQ(BuildIdentify(env, FullIdentity(), "full", traits).ToJson(), Fixture("identify_full.json"));
}

TEST(alias_matches_golden) {
  FixedClock clock;
  FixedIds ids;
  BuilderEnv env{clock, ids, "0.1.0", false};
  CHECK_EQ(BuildAlias(env, "a", "anonymous", "b", "steam", FullIdentity(), "full").ToJson(),
           Fixture("alias_full.json"));
}

TEST(truncate_caps_at_256_code_points_without_splitting) {
  CHECK_EQ(Truncate(std::string(300, 'x'), 256).size(), std::size_t(256));
  // "é" is two bytes; 3 of them truncated to 2 characters must be 4 bytes, not 3.
  CHECK_EQ(Truncate("\xC3\xA9\xC3\xA9\xC3\xA9", 2), std::string("\xC3\xA9\xC3\xA9"));
  CHECK_EQ(Truncate("short", 256), std::string("short"));
}

TEST(only_top_level_property_strings_are_truncated) {
  FixedClock clock;
  FixedIds ids;
  BuilderEnv env{clock, ids, "0.1.0", false};
  Value props = Value::MakeObject();
  props.Set("long", std::string(300, 'y'));
  const std::string json = BuildTrack(env, "e", Identity(), "anonymous", props).ToJson();
  CHECK_EQ(json.find(std::string(257, 'y')) == std::string::npos, true);
  CHECK_EQ(json.find(std::string(256, 'y')) != std::string::npos, true);
}

TEST(json_escapes_control_characters_and_quotes) {
  CHECK_EQ(Value("a\"b\\c\n\x01").ToJson(), std::string("\"a\\\"b\\\\c\\n\\u0001\""));
}

TEST(timestamp_has_seven_fraction_digits_and_handles_epoch) {
  CHECK_EQ(FormatTimestamp(std::chrono::system_clock::time_point()), std::string("1970-01-01T00:00:00.0000000Z"));
}
