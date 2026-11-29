#include "core/Dates.hpp"

#include <cstdio>

namespace Dates {

bool isLeapYear(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

Ymd fromEpochMs(int64_t ms) {
    // Floor division, so dates before 1970 work too.
    int64_t days = ms / 86400000;
    if (ms % 86400000 < 0) --days;
    // Howard Hinnant's civil_from_days.
    days += 719468;
    int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    int64_t doe = days - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1;
    int64_t m = mp < 10 ? mp + 3 : mp - 9;
    return {static_cast<int>(y + (m <= 2)), static_cast<int>(m), static_cast<int>(d)};
}

std::optional<AnniversaryQuery> anniversaryFor(const Ymd& today) {
    if (today.month == 1 && today.day == 1) return std::nullopt;
    AnniversaryQuery q;
    q.days.push_back(std::to_string(today.month) + "-" + std::to_string(today.day));
    if (today.month == 2 && today.day == 28 && !isLeapYear(today.year)) q.days.push_back("2-29");
    q.beforeYear = today.year;
    return q;
}

std::string yearsAgoLabel(std::optional<int64_t> releaseMs, const Ymd& today) {
    if (!releaseMs || *releaseMs == 0) return "";
    int diff = today.year - fromEpochMs(*releaseMs).year;
    if (diff < 1) return "";
    return diff == 1 ? "1 year ago" : std::to_string(diff) + " years ago";
}

std::string formatDate(int64_t ms) {
    static const char* MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                   "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    Ymd d = fromEpochMs(ms);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d %s %d", d.day, MONTHS[(d.month - 1) % 12], d.year);
    return buf;
}

std::string formatSize(int64_t bytes) {
    char buf[32];
    const double kb = 1024.0, mb = kb * 1024, gb = mb * 1024;
    if (bytes >= gb) {
        std::snprintf(buf, sizeof buf, "%.1f GB", bytes / gb);
    } else if (bytes >= mb) {
        std::snprintf(buf, sizeof buf, "%.0f MB", bytes / mb);
    } else {
        std::snprintf(buf, sizeof buf, "%.0f KB", bytes / kb < 1 && bytes > 0 ? 1.0 : bytes / kb);
    }
    return buf;
}

}  // namespace Dates
