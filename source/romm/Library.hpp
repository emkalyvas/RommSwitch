#pragma once

#include <string>
#include <vector>

#include "core/Dates.hpp"
#include "core/Models.hpp"
#include "romm/RommClient.hpp"

// The library as the Switch shows it, for the play mode in use.
struct Library {
    std::vector<Platform> platforms;  // playable, with games, sorted by title
    StreamingConfig streaming;        // what the server can stream (disabled when unknown)
    bool streamMode = false;          // asked for streaming and the server can do it

    std::vector<int> platformIds() const;
    const Platform* find(int id) const;
};

struct HomeData {
    Library library;
    std::vector<Rom> continuePlaying;
    std::vector<Rom> recommended;
    std::vector<Rom> anniversaries;
    std::vector<Rom> recentlyAdded;
    Dates::Ymd today;
};

namespace LibraryLoader {

inline constexpr int ROW_SIZE = 20;
inline constexpr int PAGE_SIZE = 60;
inline constexpr int MAX_RECOMMENDATIONS = 50;

// In stream mode (when the server streams): systems with a streaming container. Otherwise
// systems a RetroArch core plays here. Switch games are listed in both: they can always
// be installed.
Library library(const RommClient& client, bool wantStream);

// The home rows. Only the library itself must load; a failing row is left empty.
HomeData home(const RommClient& client, const Dates::Ymd& today, bool wantStream);

RomPage platformGames(const RommClient& client, int platformId, int offset);

std::vector<Rom> search(const RommClient& client, const std::string& term, const std::vector<int>& platformIds);

// Recommendations filtered to playable systems (the endpoint has no platform filter).
std::vector<Rom> filterToPlatforms(const std::vector<Rom>& roms, const std::vector<int>& platformIds, size_t max);

}  // namespace LibraryLoader
