#include "core/StreamSession.hpp"

#include <chrono>
#include <thread>

#include "core/ServerUrl.hpp"

StreamSession::StreamSession(StreamingBackend& backend, std::string server, StreamTimings timings)
    : backend_(backend), server_(std::move(server)), timings_(timings) {}

StreamState StreamSession::state() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
}

void StreamSession::set(StreamState s) {
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = std::move(s);
}

void StreamSession::requestStop(bool save) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopRequested_) return;
        stopRequested_ = true;
        stopSave_ = save;
    }
    wake_.notify_all();
}

bool StreamSession::sleepFor(int ms) {
    std::unique_lock<std::mutex> lock(mutex_);
    wake_.wait_for(lock, std::chrono::milliseconds(ms), [this] { return stopRequested_; });
    return !stopRequested_;
}

std::string StreamSession::claimFailure(const ApiError& e) {
    if (e.kind == ApiError::Kind::Http) {
        if (e.code == 403) return "Your RomM account isn't allowed to stream. An admin can grant the streaming permission.";
        if (e.code == 404)
            return e.detail.empty() ? "This game's system isn't set up for streaming on the server." : e.detail;
        if (e.code == 428) return "This game needs a memory card decision first. Start it once from RomM's web page.";
        if (e.code >= 500 && e.code <= 599)
            return "The streaming container didn't answer: " +
                   (e.detail.empty() ? "server error " + std::to_string(e.code) : e.detail) + ".";
    }
    return e.message();
}

void StreamSession::run(int romId, int stateId, bool endOtherFirst, const std::string& platform) {
    StreamState s;
    s.phase = StreamState::Phase::Claiming;
    set(s);

    int attemptsLeft = 0;
    if (endOtherFirst) {
        try {
            backend_.release(platform, nullptr, true);
        } catch (const ApiException& e) {
            // Already gone is fine. Anything else would only show up as a minute of
            // refused claims, so say so now.
            if (!(e.error.kind == ApiError::Kind::Http && e.error.code == 404)) {
                StreamState f;
                f.phase = StreamState::Phase::Failed;
                f.message = "Couldn't end your other game on this system. " + e.error.message();
                set(f);
                return;
            }
        }
        attemptsLeft = timings_.claimRetries;
    }

    LaunchingSession held;
    for (;;) {
        ClaimResult r = backend_.claim(romId, stateId);
        if (r.kind == ClaimResult::Kind::Started) {
            held = r.session;
            break;
        }
        if (r.kind == ClaimResult::Kind::Busy) {
            if ((r.busy.draining || r.ownSession) && attemptsLeft > 0) {
                --attemptsLeft;
                if (!sleepFor(timings_.claimRetryMs)) {
                    StreamState e;
                    e.phase = StreamState::Phase::Ended;
                    set(e);
                    return;
                }
                continue;
            }
            StreamState b;
            b.phase = StreamState::Phase::Busy;
            b.message = r.busy.message;
            b.ownSession = r.ownSession;
            b.busyRomName = r.busy.romName;
            set(b);
            return;
        }
        StreamState f;
        f.phase = StreamState::Phase::Failed;
        f.message = claimFailure(r.error);
        set(f);
        return;
    }

    // Launching: poll until the room URL appears.
    StreamState launching;
    launching.phase = StreamState::Phase::Launching;
    launching.label = held.label;
    set(launching);
    std::string url;
    int waited = 0, failures = 0;
    while (waited < timings_.launchTimeoutMs) {
        if (!sleepFor(timings_.launchPollMs)) {
            finishStop(held, false);
            return;
        }
        waited += timings_.launchPollMs;
        SessionStatus st;
        try {
            st = backend_.status(held);
        } catch (const ApiException& e) {
            if (++failures >= timings_.maxLaunchPollFailures) {
                StreamState f;
                f.phase = StreamState::Phase::Failed;
                f.message = e.error.message();
                set(f);
                return;
            }
            continue;
        }
        failures = 0;
        if (!st.active()) {
            StreamState f;
            f.phase = StreamState::Phase::Failed;
            f.message = !st.reason.empty() ? st.reason
                                           : "The game didn't start. The streaming container may be missing a BIOS, "
                                             "or the emulator failed. RomM's admin page has the details.";
            set(f);
            return;
        }
        if (!st.host.empty()) {
            url = ServerUrl::resolve(server_, st.host);
            break;
        }
        launching.launchPhase = st.extractionPhase;
        set(launching);
    }
    if (url.empty()) {
        release(held, false);
        StreamState f;
        f.phase = StreamState::Phase::Failed;
        f.message = "The game took too long to start, so it was stopped.";
        set(f);
        return;
    }

    StreamState playing;
    playing.phase = StreamState::Phase::Playing;
    playing.label = held.label;
    playing.url = url;
    set(playing);

    // Keep the claim alive until a stop is asked for or the server ends it.
    int missed = 0;
    for (;;) {
        if (!sleepFor(timings_.heartbeatMs)) {
            finishStop(held, true);
            return;
        }
        SessionStatus st;
        try {
            st = backend_.heartbeat(held);
        } catch (const ApiException&) {
            if (++missed >= timings_.maxMissedHeartbeats) {
                StreamState e;
                e.phase = StreamState::Phase::Ended;
                e.message = "Lost the connection to RomM.";
                set(e);
                return;
            }
            continue;
        }
        missed = 0;
        if (!st.active()) {
            StreamState e;
            e.phase = StreamState::Phase::Ended;
            if (!st.reason.empty()) e.message = "The session was ended: " + st.reason;
            else if (!st.endedBy.empty()) e.message = "The session was ended by " + st.endedBy + ".";
            else e.message = "The session ended on the server.";
            set(e);
            return;
        }
    }
}

void StreamSession::finishStop(const LaunchingSession& held, bool wasPlaying) {
    bool save;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        save = stopSave_;
    }
    // Nothing to save before the game is up.
    bool wantSave = save && wasPlaying;
    StreamState stopping;
    stopping.phase = StreamState::Phase::Stopping;
    stopping.saving = wantSave;
    set(stopping);
    set(wantSave ? saveAndExit(held) : release(held, false));
}

StreamState StreamSession::saveAndExit(const LaunchingSession& held) {
    const int attempts = 3;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        try {
            SaveAndExitResponse r = backend_.saveAndExit(held);
            StreamState e;
            e.phase = StreamState::Phase::Ended;
            if (r.status == "not_found") {
                e.saved = 0;
                return e;
            }
            if (r.released) {
                e.saved = r.saved ? 1 : 0;
                return e;
            }
        } catch (const ApiException& ex) {
            // The server already let go of it: nothing left to save or release.
            if (ex.error.kind == ApiError::Kind::Http && ex.error.code == 404) {
                StreamState e;
                e.phase = StreamState::Phase::Ended;
                e.saved = 0;
                return e;
            }
        }
        // Plain sleep: a stop is already under way, so the stop flag must not cut it short.
        if (attempt < attempts - 1) std::this_thread::sleep_for(std::chrono::milliseconds(timings_.releaseRetryMs));
    }
    // Last resort: release with the server's own exit save.
    return release(held, true);
}

StreamState StreamSession::release(const LaunchingSession& held, bool save) {
    StreamState e;
    e.phase = StreamState::Phase::Ended;
    try {
        backend_.release(held.platform, &held, save);
        e.saved = save ? -1 : 0;
    } catch (const ApiException&) {
        e.message = "Couldn't reach RomM to end the session. It ends by itself in a few minutes.";
    }
    return e;
}
