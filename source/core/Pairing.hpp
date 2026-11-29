#pragma once

#include <cstdint>
#include <string>

#include "core/ApiError.hpp"

// RomM's device authorization flow (RFC 8628 style), as pure decisions. The worker loop in
// PairingScreen drives it; the rules here are unit-tested on the host.
namespace Pairing {

enum class Outcome { Approved, Pending, SlowDown, Denied, Expired, Failed };

// One answer from POST /api/auth/device/token. A 400's `detail` says why it isn't approved.
Outcome classify(long httpCode, const std::string& detail, bool transportOk);

// Next poll interval after an outcome: +5 s on slow_down, doubled (max 30 s) on a failure.
int64_t nextIntervalMs(Outcome outcome, int64_t currentMs);

// The message for a failed /api/auth/device/init.
std::string startFailureMessage(const ApiError& error);

inline constexpr int64_t SLOW_DOWN_STEP_MS = 5000;
inline constexpr int64_t MAX_INTERVAL_MS = 30000;

}  // namespace Pairing
