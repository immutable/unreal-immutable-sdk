#pragma once

#include <string>
#include <utility>
#include <vector>

namespace imtbl::passport {

using Params = std::vector<std::pair<std::string, std::string>>;

// RFC 3986: everything except unreserved characters is %XX (UTF-8 bytes).
std::string PercentEncode(const std::string& s);
// Returns false on a truncated or non-hex escape. '+' is decoded as a space.
bool PercentDecode(const std::string& s, std::string* out);
// key=value pairs joined by '&', both sides percent-encoded.
std::string BuildQuery(const Params& params);

struct Redirect {
  // False if the URL is not the configured redirect, or its query is malformed.
  bool ok = false;
  // True when the URL is for our redirect URI at all (even if malformed). A false value
  // means the deep link belongs to something else and must be ignored.
  bool matched = false;
  std::string reason;
  std::string code, state, error, error_description;
};

// The URL must be `expected` followed by nothing, '/', '?' or '#'. Query values are
// percent-decoded; a repeated code/state/error parameter is rejected.
Redirect ParseRedirect(const std::string& url, const std::string& expected);

}  // namespace imtbl::passport
