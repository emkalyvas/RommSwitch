#include "core/Models.hpp"

namespace {

std::string str(const Json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return "";
    return it->get<std::string>();
}

int64_t num(const Json& j, const char* key, int64_t fallback = 0) {
    auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return fallback;
    return it->get<int64_t>();
}

bool flag(const Json& j, const char* key) {
    auto it = j.find(key);
    return it != j.end() && it->is_boolean() && it->get<bool>();
}

std::vector<std::string> strings(const Json& j, const char* key) {
    std::vector<std::string> out;
    auto it = j.find(key);
    if (it == j.end() || !it->is_array()) return out;
    for (const auto& v : *it) {
        if (v.is_string()) out.push_back(v.get<std::string>());
    }
    return out;
}

bool blank(const std::string& s) { return s.find_first_not_of(" \t\r\n") == std::string::npos; }

}  // namespace

const StreamContainer* StreamingConfig::containerFor(const std::string& slug) const {
    for (const auto& c : containers) {
        if (c.platform == slug) return &c;
    }
    return nullptr;
}

std::string Platform::title() const {
    if (!blank(customName)) return customName;
    if (!blank(displayName)) return displayName;
    return name;
}

std::string Rom::title() const {
    if (!blank(name)) return name;
    auto dot = fsName.rfind('.');
    return dot == std::string::npos || dot == 0 ? fsName : fsName.substr(0, dot);
}

std::string Rom::coverPath(bool large) const {
    const std::string& first = large ? pathCoverLarge : pathCoverSmall;
    const std::string& second = large ? pathCoverSmall : pathCoverLarge;
    if (!blank(first)) return first;
    if (!blank(second)) return second;
    if (!blank(urlCover)) return urlCover;
    return "";
}

namespace Models {

Platform platform(const Json& j) {
    Platform p;
    p.id = static_cast<int>(num(j, "id"));
    p.slug = str(j, "slug");
    p.fsSlug = str(j, "fs_slug");
    p.name = str(j, "name");
    p.displayName = str(j, "display_name");
    p.customName = str(j, "custom_name");
    p.romCount = static_cast<int>(num(j, "rom_count"));
    return p;
}

Rom rom(const Json& j) {
    Rom r;
    r.id = static_cast<int>(num(j, "id"));
    r.platformId = static_cast<int>(num(j, "platform_id"));
    r.platformSlug = str(j, "platform_slug");
    r.platformFsSlug = str(j, "platform_fs_slug");
    r.platformDisplayName = str(j, "platform_display_name");
    r.fsName = str(j, "fs_name");
    r.fsExtension = str(j, "fs_extension");
    r.fsSizeBytes = num(j, "fs_size_bytes");
    r.name = str(j, "name");
    r.summary = str(j, "summary");
    r.pathCoverSmall = str(j, "path_cover_small");
    r.pathCoverLarge = str(j, "path_cover_large");
    r.urlCover = str(j, "url_cover");
    r.regions = strings(j, "regions");
    r.hasMultipleFiles = flag(j, "has_multiple_files");
    r.titleId = str(j, "title_id");
    auto meta = j.find("metadatum");
    if (meta != j.end() && meta->is_object()) {
        r.genres = strings(*meta, "genres");
        r.companies = strings(*meta, "companies");
        int64_t released = num(*meta, "first_release_date", 0);
        if (released != 0) r.firstReleaseDateMs = released;
    }
    auto user = j.find("rom_user");
    if (user != j.end() && user->is_object()) r.lastPlayed = str(*user, "last_played");
    auto states = j.find("user_states");
    if (states != j.end() && states->is_array()) {
        for (const auto& s : *states) {
            if (s.is_object()) r.userStates.push_back({static_cast<int>(num(s, "id")), str(s, "updated_at"), str(s, "emulator")});
        }
    }
    auto files = j.find("files");
    if (files != j.end() && files->is_array()) {
        for (const auto& f : *files) {
            if (!f.is_object()) continue;
            r.files.push_back(
                {static_cast<int>(num(f, "id")), str(f, "file_name"), num(f, "file_size_bytes"), str(f, "category")});
        }
    }
    return r;
}

RomPage romPage(const Json& j) {
    RomPage page;
    auto items = j.find("items");
    if (items != j.end() && items->is_array()) {
        for (const auto& item : *items) {
            if (item.is_object()) page.items.push_back(rom(item));
        }
    }
    page.total = static_cast<int>(num(j, "total", -1));
    return page;
}

User user(const Json& j) { return {static_cast<int>(num(j, "id")), str(j, "username")}; }

DeviceAuthInit deviceAuthInit(const Json& j) {
    DeviceAuthInit d;
    d.deviceCode = str(j, "device_code");
    d.userCode = str(j, "user_code");
    d.verificationPath = str(j, "verification_path");
    d.verificationPathComplete = str(j, "verification_path_complete");
    d.expiresIn = static_cast<int>(num(j, "expires_in", 600));
    d.interval = static_cast<int>(num(j, "interval", 5));
    return d;
}

StreamingConfig streamingConfig(const Json& j) {
    StreamingConfig c;
    c.enabled = flag(j, "enabled");
    auto list = j.find("containers");
    if (list != j.end() && list->is_array()) {
        for (const auto& x : *list) {
            if (!x.is_object()) continue;
            StreamContainer s{str(x, "platform"), str(x, "label"), str(x, "emulator")};
            if (!s.platform.empty()) c.containers.push_back(s);
        }
    }
    return c;
}

LaunchingSession launchingSession(const Json& j) {
    return {str(j, "platform"), str(j, "container"), str(j, "label"), str(j, "rom_name"), str(j, "claimed_at")};
}

SessionStatus sessionStatus(const Json& j) {
    SessionStatus s;
    s.status = str(j, "status");
    s.extractionPhase = str(j, "extraction_phase");
    s.host = str(j, "host");
    auto t = j.find("termination");
    if (t != j.end() && t->is_object()) {
        s.endedBy = str(*t, "ended_by");
        s.reason = str(*t, "reason");
    }
    return s;
}

SaveAndExitResponse saveAndExit(const Json& j) { return {str(j, "status"), flag(j, "saved"), flag(j, "released")}; }

ContainerBusy containerBusy(const std::string& body) {
    ContainerBusy b;
    Json j = Json::parse(body, nullptr, false);
    if (j.is_object()) {
        auto d = j.find("detail");
        if (d != j.end() && d->is_object()) {
            b.message = str(*d, "message");
            b.draining = flag(*d, "draining");
            b.romName = str(*d, "rom_name");
        } else if (d != j.end() && d->is_string()) {
            b.message = d->get<std::string>();
        }
    }
    if (b.message.empty()) b.message = "Session in use";
    return b;
}

std::vector<int> nativeStates(const Json& j) {
    std::vector<int> out;
    auto n = j.find("native");
    if (n != j.end() && n->is_array()) {
        for (const auto& v : *n) {
            if (v.is_number_integer()) out.push_back(v.get<int>());
        }
    }
    return out;
}

std::string errorDetail(const std::string& body) {
    if (body.empty()) return "";
    Json j = Json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return "";
    auto it = j.find("detail");
    if (it == j.end()) return "";
    if (it->is_string()) return it->get<std::string>();
    if (it->is_object()) return str(*it, "message");
    return "";
}

}  // namespace Models
