#pragma once

#include "ImmutableCommon/Export.h"

// Minimal JSON value shared by the Immutable plugins (Auth, Wallet, Audience). Objects keep insertion
// order so output is deterministic (golden-vector tests compare exact strings).
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace imtbl::common {

class Value {
 public:
  using Member = std::pair<std::string, Value>;
  using Object = std::vector<Member>;
  using Array = std::vector<Value>;

  Value() = default;  // null
  Value(bool b) : v_(b) {}
  Value(int i) : v_(static_cast<std::int64_t>(i)) {}
  Value(std::int64_t i) : v_(i) {}
  Value(double d) : v_(d) {}
  Value(const char* s) : v_(std::string(s)) {}
  Value(std::string s) : v_(std::move(s)) {}
  Value(Object o) : v_(std::move(o)) {}
  Value(Array a) : v_(std::move(a)) {}

  static Value MakeObject() { return Value(Object{}); }
  static Value MakeArray() { return Value(Array{}); }

  // Sets an object member, replacing an existing one with the same key. No-op on non-objects.
  IMTBL_COMMON_API Value& Set(const std::string& key, Value value);
  // Removes an object member if present.
  IMTBL_COMMON_API void Erase(const std::string& key);
  // Appends to an array. No-op on non-arrays.
  IMTBL_COMMON_API Value& Push(Value value);

  bool IsNull() const { return std::holds_alternative<std::monostate>(v_); }
  bool IsObject() const { return std::holds_alternative<Object>(v_); }
  bool IsArray() const { return std::holds_alternative<Array>(v_); }
  bool IsNonEmptyObject() const {
    const auto* o = std::get_if<Object>(&v_);
    return o && !o->empty();
  }

  // Accessors return null / nullptr when the value has a different type.
  IMTBL_COMMON_API const Value* Find(const std::string& key) const;
  const std::string* AsString() const { return std::get_if<std::string>(&v_); }
  const std::int64_t* AsInt() const { return std::get_if<std::int64_t>(&v_); }
  const double* AsDouble() const { return std::get_if<double>(&v_); }
  const bool* AsBool() const { return std::get_if<bool>(&v_); }
  const Array* AsArray() const { return std::get_if<Array>(&v_); }
  const Object* AsObject() const { return std::get_if<Object>(&v_); }

  // Copy of an object with top-level string members truncated (nested values untouched,
  // as in the Unity SDK). Non-objects are returned unchanged.
  IMTBL_COMMON_API Value WithTruncatedStrings(std::size_t max_chars) const;

  // Compact JSON (no whitespace), strings escaped per RFC 8259, UTF-8 passed through.
  IMTBL_COMMON_API std::string ToJson() const;

  // Parses JSON text. Returns false on any syntax error or nesting deeper than 64.
  IMTBL_COMMON_API static bool Parse(const std::string& text, Value* out);

 private:
  std::variant<std::monostate, bool, std::int64_t, double, std::string, Object, Array> v_;
};

// Truncates to at most max_chars Unicode code points, never splitting a UTF-8 sequence.
// NOTE: Unity truncates UTF-16 units; the two differ only for astral characters.
IMTBL_COMMON_API std::string Truncate(const std::string& s, std::size_t max_chars);

}  // namespace imtbl::common
