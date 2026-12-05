#include "ImmutableAudienceCore/DeepLink.h"

#include <cctype>
#include <cstring>

namespace imtbl::audience {
namespace {
const char* const kUtm[] = {"utm_source", "utm_medium", "utm_campaign", "utm_term", "utm_content", "utm_id"};
const char* const kClickIds[] = {"gclid", "gbraid", "wbraid", "fbclid", "ttclid", "msclkid", "twclid", "dclid"};

bool In(const std::string& key, const char* const* list, std::size_t n) {
  for (std::size_t i = 0; i < n; ++i) {
    if (key == list[i]) return true;
  }
  return false;
}

int Hex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Lenient on purpose: a bad escape is kept literally rather than dropping the whole parameter.
std::string Decode(const std::string& s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '+') {
      out += ' ';
    } else if (s[i] == '%' && i + 2 < s.size() + 0 && Hex(s[i + 1]) >= 0 && Hex(s[i + 2]) >= 0) {
      out += static_cast<char>(Hex(s[i + 1]) * 16 + Hex(s[i + 2]));
      i += 2;
    } else {
      out += s[i];
    }
  }
  return out;
}
}  // namespace

std::optional<Value> DeepLinkProperties(const std::string& url, ConsentLevel consent) {
  if (!CanTrack(consent)) return std::nullopt;
  const std::size_t q = url.find('?');
  if (q == std::string::npos) return std::nullopt;
  const std::size_t hash = url.find('#', q);
  const std::string query = url.substr(q + 1, hash == std::string::npos ? std::string::npos : hash - q - 1);

  Value props = Value::MakeObject();
  bool any = false;
  std::size_t pos = 0;
  while (pos <= query.size()) {
    std::size_t amp = query.find('&', pos);
    if (amp == std::string::npos) amp = query.size();
    const std::string pair = query.substr(pos, amp - pos);
    pos = amp + 1;
    const std::size_t eq = pair.find('=');
    if (eq == std::string::npos) continue;
    const std::string key = Decode(pair.substr(0, eq));
    const std::string value = Decode(pair.substr(eq + 1));
    if (value.empty()) continue;
    const bool utm = In(key, kUtm, sizeof(kUtm) / sizeof(kUtm[0]));
    const bool click = In(key, kClickIds, sizeof(kClickIds) / sizeof(kClickIds[0]));
    if ((utm || (click && CanIdentify(consent))) && !props.Find(key)) {
      props.Set(key, value);
      any = true;
    }
  }
  if (!any) return std::nullopt;
  return props;
}

std::string LaunchArgsAsUrl(const std::vector<std::string>& args) {
  static const char* kHex = "0123456789ABCDEF";
  std::string query;
  for (const std::string& raw : args) {
    const std::size_t start = raw.find_first_not_of('-');
    const std::size_t eq = raw.find('=');
    if (start == std::string::npos || eq == std::string::npos || eq <= start || eq + 1 >= raw.size()) continue;
    const std::string key = raw.substr(start, eq - start);
    if (!In(key, kUtm, sizeof(kUtm) / sizeof(kUtm[0])) && !In(key, kClickIds, sizeof(kClickIds) / sizeof(kClickIds[0]))) continue;
    std::string value;
    for (unsigned char c : raw.substr(eq + 1)) {
      if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
        value += static_cast<char>(c);
      } else {
        value += '%';
        value += kHex[c >> 4];
        value += kHex[c & 15];
      }
    }
    query += (query.empty() ? "" : "&") + key + "=" + value;
  }
  return query.empty() ? std::string() : "launch://args?" + query;
}

}  // namespace imtbl::audience
