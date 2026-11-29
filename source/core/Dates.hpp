#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Calendar helpers without a time-zone database: the "released on this day" query, plus
// display formatting.
namespace Dates {

struct Ymd {
    int year = 1970;
    int month = 1;  // 1..12
    int day = 1;    // 1..31
};

bool isLeapYear(int year);

// Civil date of a UTC epoch timestamp in milliseconds.
Ymd fromEpochMs(int64_t ms);

// RomM's "Anniversaries" query (`released_days` + `released_before_year`), matching its web
// widget: January 1 is skipped (year-only dates default to it) and February 28 in a
// non-leap year also includes Feb 29.
struct AnniversaryQuery {
    std::vector<std::string> days;  // "M-D"
    int beforeYear = 0;
};
std::optional<AnniversaryQuery> anniversaryFor(const Ymd& today);

// "1 year ago" / "12 years ago", or "" when the release isn't in an earlier year.
std::string yearsAgoLabel(std::optional<int64_t> releaseMs, const Ymd& today);

// "12 Mar 1994".
std::string formatDate(int64_t ms);

// "1.4 GB", "512 MB", "96 KB".
std::string formatSize(int64_t bytes);

}  // namespace Dates
