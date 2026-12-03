#include "ImmutablePassportCore/Url.h"

#include <cctype>

namespace imtbl::passport {
namespace {

bool IsUnreserved(unsigned char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
         c == '_' || c == '~';
}

int HexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

}  // namespace

std::string PercentEncode(const std::string& s) {
  static const char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (const char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    if (IsUnreserved(c)) {
      out += ch;
    } else {
      out += '%';
      out += kHex[c >> 4];
      out += kHex[c & 15];
    }
  }
  return out;
}

bool PercentDecode(const std::string& s, std::string* out) {
  std::string r;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '+') {
      r += ' ';
    } else if (s[i] == '%') {
      if (i + 2 >= s.size()) return false;
      const int hi = HexVal(s[i + 1]);
      const int lo = HexVal(s[i + 2]);
      if (hi < 0 || lo < 0) return false;
      r += static_cast<char>(hi * 16 + lo);
      i += 2;
    } else {
      r += s[i];
    }
  }
  *out = std::move(r);
  return true;
}

std::string BuildQuery(const Params& params) {
  std::string out;
  for (const auto& p : params) {
    if (!out.empty()) out += '&';
    out += PercentEncode(p.first) + "=" + PercentEncode(p.second);
  }
  return out;
}

Redirect ParseRedirect(const std::string& url, const std::string& expected) {
  Redirect r;
  const std::size_t n = expected.size();
  if (n == 0 || url.size() < n) return r;
  // Schemes are case-insensitive (RFC 3986 section 3.1); the rest must match exactly.
  const std::size_t colon = expected.find(':');
  for (std::size_t i = 0; i < n; ++i) {
    char a = url[i], b = expected[i];
    if (colon != std::string::npos && i < colon) {
      a = static_cast<char>(std::tolower(static_cast<unsigned char>(a)));
      b = static_cast<char>(std::tolower(static_cast<unsigned char>(b)));
    }
    if (a != b) return r;
  }
  std::size_t pos = n;
  if (pos < url.size() && url[pos] == '/') ++pos;
  if (pos < url.size() && url[pos] != '?' && url[pos] != '#') return r;  // longer path, not ours
  r.matched = true;

  std::string query;
  if (pos < url.size() && url[pos] == '?') {
    const std::size_t end = url.find('#', pos);
    query = url.substr(pos + 1, end == std::string::npos ? std::string::npos : end - pos - 1);
  }

  bool seen_code = false, seen_state = false, seen_error = false, seen_desc = false;
  std::size_t start = 0;
  while (start <= query.size() && !query.empty()) {
    std::size_t amp = query.find('&', start);
    if (amp == std::string::npos) amp = query.size();
    const std::string pair = query.substr(start, amp - start);
    start = amp + 1;
    if (pair.empty()) continue;
    const std::size_t eq = pair.find('=');
    std::string key, value;
    if (!PercentDecode(pair.substr(0, eq), &key) ||
        !PercentDecode(eq == std::string::npos ? std::string() : pair.substr(eq + 1), &value)) {
      r.reason = "malformed percent-encoding in redirect";
      return r;
    }
    bool* seen = nullptr;
    std::string* dest = nullptr;
    if (key == "code") { seen = &seen_code; dest = &r.code; }
    else if (key == "state") { seen = &seen_state; dest = &r.state; }
    else if (key == "error") { seen = &seen_error; dest = &r.error; }
    else if (key == "error_description") { seen = &seen_desc; dest = &r.error_description; }
    if (!seen) continue;
    if (*seen) {
      r.reason = "repeated '" + key + "' parameter in redirect";
      return r;
    }
    *seen = true;
    *dest = value;
  }
  r.ok = true;
  return r;
}

}  // namespace imtbl::passport
