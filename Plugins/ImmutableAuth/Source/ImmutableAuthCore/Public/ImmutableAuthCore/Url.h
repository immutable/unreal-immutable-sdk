#pragma once

#include "ImmutableAuthCore/Export.h"

#include <string>
#include <utility>
#include <vector>

namespace imtbl::passport {

using Params = std::vector<std::pair<std::string, std::string>>;

// RFC 3986: everything except unreserved characters is %XX (UTF-8 bytes).
IMTBL_API std::string PercentEncode(const std::string& s);
// Returns false on a truncated or non-hex escape. '+' is decoded as a space.
IMTBL_API bool PercentDecode(const std::string& s, std::string* out);
// key=value pairs joined by '&', both sides percent-encoded.
IMTBL_API std::string BuildQuery(const Params& params);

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
IMTBL_API Redirect ParseRedirect(const std::string& url, const std::string& expected);

// A loopback redirect URI (RFC 8252 section 7.3): `http://127.0.0.1:<port><path>` (not `localhost`),
// with an explicit port 1-65535 and a path that starts with '/' (no query or fragment). False for anything else. The
// port must be fixed and registered for the client: ephemeral ports (port 0) are not supported.
IMTBL_API bool ParseLoopbackRedirect(const std::string& uri, int* port, std::string* path);

// A custom-scheme redirect URI such as `mygame://callback`: a scheme (RFC 3986: letter, then letters, digits, '+', '-',
// '.') other than http or https, then "://" and a non-empty rest. Writes the lowercased scheme. False for anything else.
IMTBL_API bool ParseCustomSchemeRedirect(const std::string& uri, std::string* scheme);

// The first command-line argument that is a redirect for `expected` (see ParseRedirect), or "" if none. This is how a
// protocol handler launch delivers the sign-in redirect to a desktop game.
IMTBL_API std::string FindRedirectInArgs(const std::vector<std::string>& args, const std::string& expected);

enum class LoopbackParse { kNeedMore, kReject, kOk };

// Reads the first request a loopback listener received (RFC 8252 section 7.3). `raw` is everything read so far.
// kOk only for `GET <target> HTTP/1.x` with exactly one Host header that is in `allowed_hosts` (compared
// case-insensitively, e.g. "127.0.0.1:8080"): a web page that rebinds its DNS name to 127.0.0.1 sends another Host.
// `target` is the path and query. kNeedMore until the header block is complete; kReject for anything else, and for
// requests over 8 KiB.
IMTBL_API LoopbackParse ParseLoopbackRequest(const std::string& raw, const std::vector<std::string>& allowed_hosts,
                                   std::string* target);

}  // namespace imtbl::passport
