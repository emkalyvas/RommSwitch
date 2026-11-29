#include "core/LocalFiles.hpp"

#include <algorithm>
#include <cctype>

namespace {

std::string extensionOf(const std::string& path) {
    auto slash = path.find_last_of('/');
    auto dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    std::string ext = path.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    return ext;
}

int depthOf(const std::string& path) { return static_cast<int>(std::count(path.begin(), path.end(), '/')); }

}  // namespace

namespace LocalFiles {

std::string safeFileName(const std::string& name) {
    std::string out;
    out.reserve(name.size());
    for (unsigned char c : name) {
        bool bad = c < 0x20 || c == 0x7F || c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' ||
                   c == '<' || c == '>' || c == '|';
        out += bad ? '_' : static_cast<char>(c);
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    size_t lead = out.find_first_not_of(' ');
    out = lead == std::string::npos ? "" : out.substr(lead);
    if (out.empty() || out == "." || out == "..") return "rom";
    return out;
}

std::optional<std::string> safeEntryPath(const std::string& entry) {
    std::string e = entry;
    std::replace(e.begin(), e.end(), '\\', '/');
    if (e.empty() || e[0] == '/') return std::nullopt;
    if (e.size() >= 2 && e[1] == ':') return std::nullopt;  // drive letter
    std::string out;
    size_t start = 0;
    while (start <= e.size()) {
        size_t end = e.find('/', start);
        std::string seg = e.substr(start, end == std::string::npos ? std::string::npos : end - start);
        start = end == std::string::npos ? e.size() + 1 : end + 1;
        if (seg.empty() || seg == ".") continue;
        if (seg == "..") return std::nullopt;
        if (seg == "__MACOSX" || seg.rfind("._", 0) == 0 || seg == ".DS_Store") return std::nullopt;
        if (!out.empty()) out += '/';
        out += safeFileName(seg);
    }
    if (out.empty()) return std::nullopt;
    return out;
}

std::optional<std::string> chooseLaunchFile(const std::vector<Candidate>& files) {
    static const std::vector<std::vector<std::string>> tiers = {
        {"m3u"},
        {"cue", "gdi", "ccd", "cdi", "toc"},
        {"chd", "pbp", "iso", "cso"},
    };
    static const std::vector<std::string> ignored = {
        "txt", "nfo", "diz", "pdf", "jpg", "jpeg", "png", "gif", "bmp", "webp", "xml", "json", "sav", "srm",
        "state", "md5", "sha1", "sfv", "url", "htm", "html", "ini", "cfg", "db", "dat", "log"};

    // Shallowest match first: a top-level .m3u beats one in a subfolder.
    for (const auto& tier : tiers) {
        const Candidate* best = nullptr;
        for (const auto& f : files) {
            if (std::find(tier.begin(), tier.end(), extensionOf(f.path)) == tier.end()) continue;
            if (!best || depthOf(f.path) < depthOf(best->path) ||
                (depthOf(f.path) == depthOf(best->path) && f.path < best->path)) {
                best = &f;
            }
        }
        if (best) return best->path;
    }
    const Candidate* largest = nullptr;
    for (const auto& f : files) {
        std::string ext = extensionOf(f.path);
        if (std::find(ignored.begin(), ignored.end(), ext) != ignored.end()) continue;
        if (!largest || f.size > largest->size) largest = &f;
    }
    if (largest) return largest->path;
    return std::nullopt;
}

std::string withoutDevice(const std::string& path) {
    auto colon = path.find(":/");
    auto slash = path.find('/');
    if (colon != std::string::npos && colon < slash) return path.substr(colon + 1);
    return path;
}

}  // namespace LocalFiles
