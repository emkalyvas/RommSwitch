#include "romm/Library.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "core/Cores.hpp"

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

template <class F>
std::vector<Rom> orEmpty(F&& f) {
    try {
        return f();
    } catch (const ApiException& e) {
        // Losing the sign-in must still reach the screen, so it can show pairing again.
        if (e.error.kind == ApiError::Kind::Unauthorized) throw;
        return {};
    }
}

}  // namespace

std::vector<int> Library::platformIds() const {
    std::vector<int> ids;
    ids.reserve(platforms.size());
    for (const auto& p : platforms) ids.push_back(p.id);
    return ids;
}

const Platform* Library::find(int id) const {
    for (const auto& p : platforms) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

namespace LibraryLoader {

Library library(const RommClient& client, bool wantStream) {
    Library lib;
    try {
        lib.streaming = client.streamingConfig();
    } catch (const ApiException& e) {
        if (e.error.kind == ApiError::Kind::Unauthorized) throw;
        // Older servers, or no streaming permission: local play only.
    }
    lib.streamMode = wantStream && lib.streaming.available();
    for (auto& p : client.platforms()) {
        bool usable = Cores::isSwitchSystem(p.slug, p.fsSlug) ||
                      (lib.streamMode ? lib.streaming.containerFor(p.slug) != nullptr : Cores::isPlayable(p.slug, p.fsSlug));
        if (p.romCount > 0 && usable) lib.platforms.push_back(std::move(p));
    }
    std::sort(lib.platforms.begin(), lib.platforms.end(),
              [](const Platform& a, const Platform& b) { return lower(a.title()) < lower(b.title()); });
    return lib;
}

std::vector<Rom> filterToPlatforms(const std::vector<Rom>& roms, const std::vector<int>& platformIds, size_t max) {
    std::set<int> allowed(platformIds.begin(), platformIds.end());
    std::set<int> seen;
    std::vector<Rom> out;
    for (const auto& r : roms) {
        if (out.size() >= max) break;
        if (!allowed.count(r.platformId) || !seen.insert(r.id).second) continue;
        out.push_back(r);
    }
    return out;
}

HomeData home(const RommClient& client, const Dates::Ymd& today, bool wantStream) {
    HomeData data;
    data.today = today;
    data.library = library(client, wantStream);
    auto ids = data.library.platformIds();
    if (ids.empty()) return data;

    data.continuePlaying = orEmpty([&] {
        RomQuery q;
        q.platformIds = ids;
        q.lastPlayed = true;
        q.orderBy = "last_played";
        q.orderDir = "desc";
        q.limit = ROW_SIZE;
        return client.roms(q).items;
    });
    data.recommended = orEmpty(
        [&] { return filterToPlatforms(client.recommendations(MAX_RECOMMENDATIONS), ids, ROW_SIZE); });
    data.anniversaries = orEmpty([&] {
        auto a = Dates::anniversaryFor(today);
        if (!a) return std::vector<Rom>{};
        RomQuery q;
        q.platformIds = ids;
        q.releasedDays = a->days;
        q.releasedBeforeYear = a->beforeYear;
        q.orderBy = "first_release_date";
        q.orderDir = "asc";
        q.limit = ROW_SIZE;
        return client.roms(q).items;
    });
    data.recentlyAdded = orEmpty([&] {
        // `matched` hides scanned junk (gamelist.xml, *.sqlite) that RomM lists as games.
        RomQuery q;
        q.platformIds = ids;
        q.matched = true;
        q.orderBy = "created_at";
        q.orderDir = "desc";
        q.limit = ROW_SIZE;
        return client.roms(q).items;
    });
    return data;
}

RomPage platformGames(const RommClient& client, int platformId, int offset) {
    RomQuery q;
    q.platformIds = {platformId};
    q.orderBy = "name";
    q.orderDir = "asc";
    q.limit = PAGE_SIZE;
    q.offset = offset;
    return client.roms(q);
}

std::vector<Rom> search(const RommClient& client, const std::string& term, const std::vector<int>& platformIds) {
    if (platformIds.empty() || term.find_first_not_of(' ') == std::string::npos) return {};
    RomQuery q;
    q.platformIds = platformIds;
    q.searchTerm = term;
    q.orderBy = "name";
    q.limit = PAGE_SIZE;
    return client.roms(q).items;
}

}  // namespace LibraryLoader
