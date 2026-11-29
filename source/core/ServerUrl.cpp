#include "core/ServerUrl.hpp"

#include <algorithm>
#include <cctype>

namespace {

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

// Length of a "scheme://" prefix, or 0.
size_t schemeLength(const std::string& s) {
    if (s.empty() || !std::isalpha(static_cast<unsigned char>(s[0]))) return 0;
    size_t i = 1;
    while (i < s.size()) {
        unsigned char c = s[i];
        if (std::isalnum(c) || c == '+' || c == '.' || c == '-') {
            ++i;
            continue;
        }
        break;
    }
    if (s.compare(i, 3, "://") == 0) return i;
    return 0;
}

struct Parts {
    std::string scheme, host, port, rest;  // rest = path + query + fragment
};

std::optional<Parts> split(const std::string& url) {
    size_t sl = schemeLength(url);
    if (sl == 0) return std::nullopt;
    Parts p;
    p.scheme = lower(url.substr(0, sl));
    size_t start = sl + 3;
    size_t end = url.find_first_of("/?#", start);
    std::string authority = url.substr(start, end == std::string::npos ? std::string::npos : end - start);
    p.rest = end == std::string::npos ? "" : url.substr(end);
    if (authority.empty() || authority.find('@') != std::string::npos) return std::nullopt;
    if (authority[0] == '[') {  // IPv6 literal
        size_t close = authority.find(']');
        if (close == std::string::npos) return std::nullopt;
        p.host = lower(authority.substr(0, close + 1));
        std::string after = authority.substr(close + 1);
        if (!after.empty()) {
            if (after[0] != ':') return std::nullopt;
            p.port = after.substr(1);
        }
    } else {
        size_t colon = authority.rfind(':');
        if (colon != std::string::npos) {
            p.host = lower(authority.substr(0, colon));
            p.port = authority.substr(colon + 1);
        } else {
            p.host = lower(authority);
        }
    }
    if (p.host.empty()) return std::nullopt;
    if (!p.port.empty()) {
        if (p.port.size() > 5 || !std::all_of(p.port.begin(), p.port.end(), ::isdigit)) return std::nullopt;
        long n = std::stol(p.port);
        if (n < 1 || n > 65535) return std::nullopt;
    } else if (authority.back() == ':') {
        return std::nullopt;
    }
    for (unsigned char c : p.host) {
        if (std::isspace(c)) return std::nullopt;
    }
    return p;
}

std::string hostPort(const Parts& p) { return p.port.empty() ? p.host : p.host + ":" + p.port; }

const char* HEX = "0123456789ABCDEF";

}  // namespace

namespace ServerUrl {

std::optional<std::string> normalize(const std::string& input) {
    std::string t = trim(input);
    if (t.empty()) return std::nullopt;
    // Scheme first: stripping slashes before would turn "https://" into the host "https".
    std::string withScheme = t;
    if (schemeLength(t) == 0) {
        while (!withScheme.empty() && withScheme.back() == '/') withScheme.pop_back();
        withScheme = "https://" + withScheme;
    }
    auto p = split(withScheme);
    if (!p) return std::nullopt;
    if (p->scheme != "http" && p->scheme != "https") return std::nullopt;
    if (p->rest.find_first_of("?#") != std::string::npos) return std::nullopt;
    std::string path = p->rest;
    while (!path.empty() && path.back() == '/') path.pop_back();
    return p->scheme + "://" + hostPort(*p) + path;
}

std::string origin(const std::string& url) {
    auto p = split(url);
    if (!p) return "";
    return p->scheme + "://" + hostPort(*p);
}

std::string resolve(const std::string& server, const std::string& link) {
    if (link.rfind("https://", 0) == 0 || link.rfind("http://", 0) == 0) return link;
    if (link.rfind("//", 0) == 0) {
        auto p = split(server);
        return (p ? p->scheme : std::string("https")) + ":" + link;
    }
    if (!link.empty() && link[0] == '/') return origin(server) + link;
    return origin(server) + "/" + link;
}

bool sameOrigin(const std::string& a, const std::string& b) {
    std::string oa = origin(a);
    return !oa.empty() && oa == origin(b);
}

bool isSecure(const std::string& server) { return server.rfind("https://", 0) == 0; }

std::string encodeComponent(const std::string& s) {
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += HEX[c >> 4];
            out += HEX[c & 15];
        }
    }
    return out;
}

std::string sanitize(const std::string& url) {
    std::string out;
    out.reserve(url.size() + 16);
    for (unsigned char c : url) {
        bool bad = c <= 0x20 || c >= 0x7F || c == '"' || c == '<' || c == '>' || c == '\\' || c == '^' ||
                   c == '`' || c == '{' || c == '|' || c == '}';
        if (bad) {
            out += '%';
            out += HEX[c >> 4];
            out += HEX[c & 15];
        } else {
            out += static_cast<char>(c);
        }
    }
    return out;
}

}  // namespace ServerUrl
