#include "core/Pairing.hpp"

#include <algorithm>

namespace Pairing {

Outcome classify(long httpCode, const std::string& detail, bool transportOk) {
    if (!transportOk) return Outcome::Failed;
    if (httpCode >= 200 && httpCode < 300) return Outcome::Approved;
    if (httpCode == 400) {
        if (detail == "authorization_pending") return Outcome::Pending;
        if (detail == "slow_down") return Outcome::SlowDown;
        if (detail == "access_denied") return Outcome::Denied;
        if (detail == "expired_token") return Outcome::Expired;
    }
    return Outcome::Failed;
}

int64_t nextIntervalMs(Outcome outcome, int64_t currentMs) {
    switch (outcome) {
        case Outcome::SlowDown:
            return currentMs + SLOW_DOWN_STEP_MS;
        case Outcome::Failed:
            // Rate limited or unreachable: keep the code on screen and back off.
            return std::min(currentMs * 2, MAX_INTERVAL_MS);
        default:
            return currentMs;
    }
}

std::string startFailureMessage(const ApiError& error) {
    if (error.kind == ApiError::Kind::Http && error.code == 404)
        return "This RomM server doesn't support QR sign-in. RommSwitch needs RomM 5.1 or newer.";
    if (error.kind == ApiError::Kind::Http && error.code == 429)
        return "Too many sign-in attempts from this network. Wait a few minutes and try again.";
    return error.message();
}

}  // namespace Pairing
