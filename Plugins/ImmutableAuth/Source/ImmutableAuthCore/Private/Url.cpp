#include "ImmutableAuthCore/Url.h"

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

bool ParseCustomSchemeRedirect(const std::string& uri, std::string* scheme) {
  const std::size_t sep = uri.find("://");
  if (sep == std::string::npos || sep == 0 || sep + 3 >= uri.size()) return false;
  std::string s = uri.substr(0, sep);
  if (!std::isalpha(static_cast<unsigned char>(s[0]))) return false;
  for (char& c : s) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (!std::isalnum(u) && c != '+' && c != '-' && c != '.') return false;
    c = static_cast<char>(std::tolower(u));
  }
  if (s == "http" || s == "https") return false;
  if (scheme) *scheme = s;
  return true;
}

std::string FindRedirectInArgs(const std::vector<std::string>& args, const std::string& expected) {
  for (const std::string& a : args) {
    if (ParseRedirect(a, expected).matched) return a;
  }
  return std::string();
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

namespace {
std::string Lower(std::string s) {
  for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return s;
}
}  // namespace

bool ParseLoopbackRedirect(const std::string& uri, int* port, std::string* path) {
  std::string rest;
  // 127.0.0.1 only: `localhost` may resolve to ::1, where the listener is not bound (RFC 8252 section 8.3).
  if (uri.rfind("http://127.0.0.1:", 0) == 0) rest = uri.substr(17);
  else return false;
  std::size_t i = 0;
  long p = 0;
  while (i < rest.size() && rest[i] >= '0' && rest[i] <= '9' && i < 5) p = p * 10 + (rest[i++] - '0');
  if (i == 0 || p < 1 || p > 65535 || i >= rest.size() || rest[i] != '/') return false;
  const std::string pth = rest.substr(i);
  if (pth.find_first_of("?#") != std::string::npos) return false;
  *port = static_cast<int>(p);
  *path = pth;
  return true;
}

LoopbackParse ParseLoopbackRequest(const std::string& raw, const std::vector<std::string>& allowed_hosts,
                                   std::string* target) {
  constexpr std::size_t kMax = 8192;
  const std::size_t end = raw.find("\r\n\r\n");
  if (end == std::string::npos) return raw.size() >= kMax ? LoopbackParse::kReject : LoopbackParse::kNeedMore;
  if (end + 4 > kMax) return LoopbackParse::kReject;

  const std::size_t line_end = raw.find("\r\n");
  const std::string line = raw.substr(0, line_end);
  if (line.rfind("GET /", 0) != 0) return LoopbackParse::kReject;
  const std::size_t sp = line.find(' ', 4);
  if (sp == std::string::npos) return LoopbackParse::kReject;
  const std::string version = line.substr(sp + 1);
  if (version != "HTTP/1.1" && version != "HTTP/1.0") return LoopbackParse::kReject;
  const std::string path = line.substr(4, sp - 4);
  for (const char c : path) {
    if (c == ' ' || c < 0x21 || c == 0x7f) return LoopbackParse::kReject;
  }

  int hosts = 0;
  bool host_ok = false;
  std::size_t pos = line_end + 2;
  while (pos < end + 2) {
    const std::size_t next = raw.find("\r\n", pos);
    const std::string header = raw.substr(pos, next - pos);
    pos = next + 2;
    const std::size_t colon = header.find(':');
    if (colon == std::string::npos || Lower(header.substr(0, colon)) != "host") continue;
    ++hosts;
    std::string value = header.substr(colon + 1);
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.erase(0, 1);
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) value.pop_back();
    for (const std::string& a : allowed_hosts) if (Lower(a) == Lower(value)) host_ok = true;
  }
  if (hosts != 1 || !host_ok) return LoopbackParse::kReject;
  *target = path;
  return LoopbackParse::kOk;
}

}  // namespace imtbl::passport
