#include "ImmutableAudienceCore/Value.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace imtbl::audience {
namespace {

void AppendString(std::string& out, const std::string& s) {
  out += '"';
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  out += '"';
}

void AppendUtf8(std::string& out, unsigned cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

class Parser {
 public:
  explicit Parser(const std::string& t) : t_(t) {}

  bool ParseDocument(Value* out) {
    SkipWs();
    if (!ParseValue(out, 0)) return false;
    SkipWs();
    return pos_ == t_.size();
  }

 private:
  static constexpr int kMaxDepth = 64;

  void SkipWs() {
    while (pos_ < t_.size() && (t_[pos_] == ' ' || t_[pos_] == '\t' || t_[pos_] == '\n' || t_[pos_] == '\r')) ++pos_;
  }
  bool Eat(char c) {
    if (pos_ < t_.size() && t_[pos_] == c) {
      ++pos_;
      return true;
    }
    return false;
  }
  bool EatWord(const char* w) {
    std::size_t n = 0;
    while (w[n]) ++n;
    if (t_.compare(pos_, n, w) != 0) return false;
    pos_ += n;
    return true;
  }

  bool ParseValue(Value* out, int depth) {
    if (pos_ >= t_.size()) return false;
    const char c = t_[pos_];
    // Depth counts containers from 0, so the 65th nested one is the first refused.
    if ((c == '{' || c == '[') && depth >= kMaxDepth) return false;
    if (c == '{') return ParseObject(out, depth);
    if (c == '[') return ParseArray(out, depth);
    if (c == '"') {
      std::string s;
      if (!ParseString(&s)) return false;
      *out = Value(std::move(s));
      return true;
    }
    if (EatWord("true")) { *out = Value(true); return true; }
    if (EatWord("false")) { *out = Value(false); return true; }
    if (EatWord("null")) { *out = Value(); return true; }
    return ParseNumber(out);
  }

  bool ParseObject(Value* out, int depth) {
    ++pos_;  // {
    Value obj = Value::MakeObject();
    SkipWs();
    if (Eat('}')) { *out = std::move(obj); return true; }
    for (;;) {
      SkipWs();
      std::string key;
      if (pos_ >= t_.size() || t_[pos_] != '"' || !ParseString(&key)) return false;
      SkipWs();
      if (!Eat(':')) return false;
      SkipWs();
      Value v;
      if (!ParseValue(&v, depth + 1)) return false;
      obj.Set(key, std::move(v));
      SkipWs();
      if (Eat(',')) continue;
      if (Eat('}')) break;
      return false;
    }
    *out = std::move(obj);
    return true;
  }

  bool ParseArray(Value* out, int depth) {
    ++pos_;  // [
    Value arr = Value::MakeArray();
    SkipWs();
    if (Eat(']')) { *out = std::move(arr); return true; }
    for (;;) {
      SkipWs();
      Value v;
      if (!ParseValue(&v, depth + 1)) return false;
      arr.Push(std::move(v));
      SkipWs();
      if (Eat(',')) continue;
      if (Eat(']')) break;
      return false;
    }
    *out = std::move(arr);
    return true;
  }

  bool ParseHex4(unsigned* cp) {
    if (pos_ + 4 > t_.size()) return false;
    unsigned v = 0;
    for (int i = 0; i < 4; ++i) {
      const char h = t_[pos_++];
      v <<= 4;
      if (h >= '0' && h <= '9') v |= static_cast<unsigned>(h - '0');
      else if (h >= 'a' && h <= 'f') v |= static_cast<unsigned>(h - 'a' + 10);
      else if (h >= 'A' && h <= 'F') v |= static_cast<unsigned>(h - 'A' + 10);
      else return false;
    }
    *cp = v;
    return true;
  }

  bool ParseString(std::string* out) {
    ++pos_;  // opening quote
    while (pos_ < t_.size()) {
      const unsigned char c = static_cast<unsigned char>(t_[pos_++]);
      if (c == '"') return true;
      if (c < 0x20) return false;
      if (c != '\\') {
        *out += static_cast<char>(c);
        continue;
      }
      if (pos_ >= t_.size()) return false;
      const char e = t_[pos_++];
      switch (e) {
        case '"': *out += '"'; break;
        case '\\': *out += '\\'; break;
        case '/': *out += '/'; break;
        case 'b': *out += '\b'; break;
        case 'f': *out += '\f'; break;
        case 'n': *out += '\n'; break;
        case 'r': *out += '\r'; break;
        case 't': *out += '\t'; break;
        case 'u': {
          unsigned cp = 0;
          if (!ParseHex4(&cp)) return false;
          if (cp >= 0xD800 && cp < 0xDC00) {  // high surrogate: need a low one
            unsigned lo = 0;
            if (!(Eat('\\') && Eat('u') && ParseHex4(&lo)) || lo < 0xDC00 || lo > 0xDFFF) return false;
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            return false;
          }
          AppendUtf8(*out, cp);
          break;
        }
        default: return false;
      }
    }
    return false;
  }

  bool ParseNumber(Value* out) {
    const std::size_t start = pos_;
    bool is_float = false;
    Eat('-');
    if (pos_ >= t_.size()) return false;
    if (t_[pos_] == '0') {
      ++pos_;
    } else if (t_[pos_] >= '1' && t_[pos_] <= '9') {
      while (pos_ < t_.size() && t_[pos_] >= '0' && t_[pos_] <= '9') ++pos_;
    } else {
      return false;
    }
    if (Eat('.')) {
      is_float = true;
      const std::size_t d = pos_;
      while (pos_ < t_.size() && t_[pos_] >= '0' && t_[pos_] <= '9') ++pos_;
      if (pos_ == d) return false;
    }
    if (pos_ < t_.size() && (t_[pos_] == 'e' || t_[pos_] == 'E')) {
      is_float = true;
      ++pos_;
      if (pos_ < t_.size() && (t_[pos_] == '+' || t_[pos_] == '-')) ++pos_;
      const std::size_t d = pos_;
      while (pos_ < t_.size() && t_[pos_] >= '0' && t_[pos_] <= '9') ++pos_;
      if (pos_ == d) return false;
    }
    const std::string num = t_.substr(start, pos_ - start);
    if (!is_float) {
      char* end = nullptr;
      errno = 0;
      const long long v = std::strtoll(num.c_str(), &end, 10);
      if (errno == 0) {
        *out = Value(static_cast<std::int64_t>(v));
        return true;
      }
    }
    const double d = std::strtod(num.c_str(), nullptr);
    if (!std::isfinite(d)) return false;  // 1e999
    *out = Value(d);
    return true;
  }

  const std::string& t_;
  std::size_t pos_ = 0;
};

}  // namespace

Value& Value::Set(const std::string& key, Value value) {
  if (auto* o = std::get_if<Object>(&v_)) {
    for (auto& m : *o) {
      if (m.first == key) {
        m.second = std::move(value);
        return *this;
      }
    }
    o->emplace_back(key, std::move(value));
  }
  return *this;
}

void Value::Erase(const std::string& key) {
  if (auto* o = std::get_if<Object>(&v_)) {
    for (auto it = o->begin(); it != o->end(); ++it) {
      if (it->first == key) {
        o->erase(it);
        return;
      }
    }
  }
}

Value& Value::Push(Value value) {
  if (auto* a = std::get_if<Array>(&v_)) a->push_back(std::move(value));
  return *this;
}

const Value* Value::Find(const std::string& key) const {
  if (const auto* o = std::get_if<Object>(&v_)) {
    for (const auto& m : *o) {
      if (m.first == key) return &m.second;
    }
  }
  return nullptr;
}

bool Value::Parse(const std::string& text, Value* out) {
  Parser p(text);
  Value v;
  if (!p.ParseDocument(&v)) return false;
  *out = std::move(v);
  return true;
}

std::string Value::ToJson() const {
  std::string out;
  if (std::holds_alternative<std::monostate>(v_)) {
    out = "null";
  } else if (const auto* b = std::get_if<bool>(&v_)) {
    out = *b ? "true" : "false";
  } else if (const auto* i = std::get_if<std::int64_t>(&v_)) {
    out = std::to_string(*i);
  } else if (const auto* d = std::get_if<double>(&v_)) {
    // JSON has no NaN or infinity, and the server rejects the whole batch for one: send null instead.
    if (!std::isfinite(*d)) return "null";
    // Shortest representation that round-trips (0.1 stays "0.1").
    char buf[40];
    for (int prec = 15; prec <= 17; ++prec) {
      std::snprintf(buf, sizeof buf, "%.*g", prec, *d);
      if (std::strtod(buf, nullptr) == *d) break;
    }
    out = buf;
  } else if (const auto* s = std::get_if<std::string>(&v_)) {
    AppendString(out, *s);
  } else if (const auto* o = std::get_if<Object>(&v_)) {
    out = "{";
    bool first = true;
    for (const auto& m : *o) {
      if (!first) out += ',';
      first = false;
      AppendString(out, m.first);
      out += ':';
      out += m.second.ToJson();
    }
    out += '}';
  } else if (const auto* a = std::get_if<Array>(&v_)) {
    out = "[";
    bool first = true;
    for (const auto& e : *a) {
      if (!first) out += ',';
      first = false;
      out += e.ToJson();
    }
    out += ']';
  }
  return out;
}

std::string Truncate(const std::string& s, std::size_t max_chars) {
  std::size_t chars = 0;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {  // not a continuation byte
      if (chars == max_chars) return s.substr(0, i);
      ++chars;
    }
  }
  // Bytes that are all continuation bytes (invalid UTF-8) never count as characters: cap them too.
  return s.size() > max_chars * 4 ? s.substr(0, max_chars * 4) : s;
}

Value Value::WithTruncatedStrings(std::size_t max_chars) const {
  const auto* o = std::get_if<Object>(&v_);
  if (!o) return *this;
  Object out;
  out.reserve(o->size());
  for (const auto& m : *o) {
    const auto* s = std::get_if<std::string>(&m.second.v_);
    out.emplace_back(m.first, s ? Value(Truncate(*s, max_chars)) : m.second);
  }
  return Value(std::move(out));
}

}  // namespace imtbl::audience
