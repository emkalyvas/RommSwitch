#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <string>

#include "core/ApiError.hpp"
#include "core/Models.hpp"

// One RomM streaming session, from claim to save-and-exit. Pure (the server is behind
// StreamingBackend), so it is unit-tested on the PC with a fake backend and short timings.

struct ClaimResult {
    enum class Kind { Started, Busy, Failed } kind = Kind::Failed;
    LaunchingSession session;
    ContainerBusy busy;
    // The caller holds one of the busy containers already (often a session a crash left).
    bool ownSession = false;
    ApiError error;
};

// RomM's streaming routes. Calls other than claim() throw ApiException.
class StreamingBackend {
public:
    virtual ~StreamingBackend() = default;
    virtual ClaimResult claim(int romId, int stateId) = 0;  // stateId 0 = new game
    virtual SessionStatus status(const LaunchingSession& s) = 0;
    virtual SessionStatus heartbeat(const LaunchingSession& s) = 0;
    virtual SaveAndExitResponse saveAndExit(const LaunchingSession& s) = 0;
    // Ends a session. Without `s`, ends the caller's own one on `platform`.
    virtual void release(const std::string& platform, const LaunchingSession* s, bool save) = 0;
};

struct StreamTimings {
    int launchPollMs = 1500;
    int launchTimeoutMs = 11 * 60 * 1000;
    int heartbeatMs = 30000;  // RomM reaps a claim after 180 s without one
    int maxMissedHeartbeats = 5;
    int maxLaunchPollFailures = 10;
    int releaseRetryMs = 2000;
    int claimRetryMs = 3000;
    int claimRetries = 20;
};

struct StreamState {
    enum class Phase { Claiming, Launching, Playing, Busy, Stopping, Ended, Failed } phase = Phase::Claiming;
    std::string label;        // the emulator ("RA Snes9x")
    std::string launchPhase;  // RomM's extraction phase while launching
    std::string url;          // the room, once playing
    std::string message;      // why it is busy, failed or ended
    std::string busyRomName;
    bool ownSession = false;  // Busy: it's this user's own other session
    bool saving = false;      // Stopping
    int saved = -1;           // Ended: 1 saved, 0 not, -1 unknown

    bool live() const { return phase == Phase::Claiming || phase == Phase::Launching || phase == Phase::Playing; }
};

class StreamSession {
public:
    StreamSession(StreamingBackend& backend, std::string server, StreamTimings timings = {});

    // Blocking, on a worker thread: the whole session. `endOtherFirst` first ends the
    // caller's own session on `platform`, then claims (retrying while it drains).
    void run(int romId, int stateId, bool endOtherFirst, const std::string& platform);

    // Any thread: save (or not) and give the container back. Safe in any state.
    void requestStop(bool save);

    StreamState state() const;

private:
    void set(StreamState s);
    // Sleeps up to `ms`; false when a stop was requested meanwhile.
    bool sleepFor(int ms);
    void finishStop(const LaunchingSession& held, bool wasPlaying);
    StreamState saveAndExit(const LaunchingSession& held);
    StreamState release(const LaunchingSession& held, bool save);
    static std::string claimFailure(const ApiError& e);

    StreamingBackend& backend_;
    std::string server_;
    StreamTimings timings_;

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    StreamState state_;
    bool stopRequested_ = false;
    bool stopSave_ = true;
};
