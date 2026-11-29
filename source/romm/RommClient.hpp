#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/ApiError.hpp"
#include "core/Models.hpp"
#include "core/Pairing.hpp"
#include "core/StreamSession.hpp"
#include "net/Http.hpp"

// How this install introduces itself when pairing.
struct DeviceInfo {
    std::string identifier;
    std::string name;
    std::string appVersion;
};

struct RomQuery {
    std::vector<int> platformIds;
    std::string searchTerm;
    bool lastPlayed = false;
    bool matched = false;
    std::vector<std::string> releasedDays;
    int releasedBeforeYear = 0;
    std::string orderBy;
    std::string orderDir;
    int limit = 50;
    int offset = 0;
};

struct PollResult {
    Pairing::Outcome outcome = Pairing::Outcome::Pending;
    std::string token;  // when Approved
    ApiError error;     // when Failed
};

// The slice of RomM's REST API RommSwitch uses. Immutable after construction, so worker
// threads share it freely. Every call throws ApiException on failure.
//
// The bearer token goes only to the server's own origin, never to cover images hosted
// elsewhere.
class RommClient {
public:
    RommClient(std::string server, std::string token);

    const std::string& server() const { return server_; }
    bool signedIn() const { return !token_.empty(); }

    // Library
    std::string serverVersion() const;
    User me() const;
    std::vector<Platform> platforms() const;
    RomPage roms(const RomQuery& query) const;
    std::vector<Rom> recommendations(int limit) const;
    Rom rom(int id) const;
    // Sets "last played" to now, so the game leads Continue playing everywhere.
    void markPlayed(int romId) const;

    // Streaming
    StreamingConfig streamingConfig() const;
    // State ids the stream can resume as they are.
    std::vector<int> streamStates(int romId) const;
    ClaimResult claimSession(int romId, int stateId) const;  // never throws
    SessionStatus sessionStatus(const LaunchingSession& s) const;
    SessionStatus sessionHeartbeat(const LaunchingSession& s) const;
    SaveAndExitResponse saveAndExit(const LaunchingSession& s) const;
    void releaseSession(const std::string& platform, const LaunchingSession* s, bool save) const;

    // Pairing
    DeviceAuthInit deviceAuthInit(const DeviceInfo& device) const;
    PollResult deviceAuthPoll(const std::string& deviceCode) const;

    // Downloads
    std::string romContentUrl(const Rom& rom) const;
    // One file of a multi-file game (GET /api/roms/{file id}/files/content/{name}).
    std::string romFileUrl(const RomFile& file) const;
    std::vector<std::string> headersFor(const std::string& url) const;
    std::string absolute(const std::string& link) const;

    // Read the library, write play state.
    static const std::vector<std::string>& requestedScopes();
    static constexpr const char* CLIENT = "rommswitch";
    static constexpr const char* PLATFORM = "nintendo-switch";

private:
    using Query = std::vector<std::pair<std::string, std::string>>;

    Http::Response call(const std::string& method, const std::string& path, const Query& query = {},
                        const std::string& body = "", long timeoutSec = 30) const;
    Json getJson(const std::string& path, const Query& query = {}) const;
    std::string url(const std::string& path, const Query& query) const;

    std::string server_;
    std::string token_;
};

// StreamSession's view of the client.
class RommStreamingBackend : public StreamingBackend {
public:
    explicit RommStreamingBackend(std::shared_ptr<const RommClient> client) : client_(std::move(client)) {}
    ClaimResult claim(int romId, int stateId) override { return client_->claimSession(romId, stateId); }
    SessionStatus status(const LaunchingSession& s) override { return client_->sessionStatus(s); }
    SessionStatus heartbeat(const LaunchingSession& s) override { return client_->sessionHeartbeat(s); }
    SaveAndExitResponse saveAndExit(const LaunchingSession& s) override { return client_->saveAndExit(s); }
    void release(const std::string& platform, const LaunchingSession* s, bool save) override {
        client_->releaseSession(platform, s, save);
    }

private:
    std::shared_ptr<const RommClient> client_;
};
