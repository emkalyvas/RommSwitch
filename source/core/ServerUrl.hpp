#pragma once

#include <optional>
#include <string>

// Server address handling: what the user typed, the origin, and absolute links.
// Pure string logic (no libnx), unit-tested on the host.
namespace ServerUrl {

// Turns what was typed into a canonical server address, or nullopt when it cannot be one.
// A missing scheme means https and trailing slashes are dropped, so "games.example.com/"
// becomes "https://games.example.com".
std::optional<std::string> normalize(const std::string& input);

// Scheme, host and port only ("" when the URL can't be parsed).
std::string origin(const std::string& url);

// Resolves a link the server handed back: full URLs, protocol-relative, origin-absolute
// ("/assets/...") or relative paths.
std::string resolve(const std::string& server, const std::string& link);

bool sameOrigin(const std::string& a, const std::string& b);

bool isSecure(const std::string& server);

// Percent-encodes everything except RFC 3986 unreserved characters (for path segments
// and query values).
std::string encodeComponent(const std::string& s);

// Percent-encodes characters that are never valid in a URL (spaces, quotes, non-ASCII...)
// and leaves existing escapes and URL syntax alone. RomM cover paths carry an unencoded
// timestamp ("?ts=2026-03-29 17:01:05") that curl would otherwise refuse.
std::string sanitize(const std::string& url);

}  // namespace ServerUrl
