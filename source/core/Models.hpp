#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

// Only the fields the app reads. Shapes follow RomM 5.4.1's OpenAPI schema
// (the server's /openapi.json). Parsing is lenient: missing or null fields
// get defaults, unknown fields are ignored.

using Json = nlohmann::json;

struct Platform {
    int id = 0;
    std::string slug;
    std::string fsSlug;
    std::string name;
    std::string displayName;
    std::string customName;
    int romCount = 0;

    // RomM sends "" rather than null for an unset custom name.
    std::string title() const;
};

struct RomFile {
    int id = 0;
    std::string fileName;
    int64_t sizeBytes = 0;
    std::string category;  // game, update, dlc, ... ("" when unset)
};

// A save state of the signed-in user (detailed record only).
struct RomState {
    int id = 0;
    std::string updatedAt;
    std::string emulator;
};

struct Rom {
    int id = 0;
    int platformId = 0;
    std::string platformSlug;
    std::string platformFsSlug;
    std::string platformDisplayName;
    std::string fsName;
    std::string fsExtension;
    int64_t fsSizeBytes = 0;
    std::string name;
    std::string summary;
    std::string pathCoverSmall;
    std::string pathCoverLarge;
    std::string urlCover;
    std::vector<std::string> genres;
    std::vector<std::string> companies;
    std::vector<std::string> regions;
    std::optional<int64_t> firstReleaseDateMs;
    std::string lastPlayed;
    bool hasMultipleFiles = false;
    std::string titleId;  // Switch title id, when RomM knows it
    std::vector<RomFile> files;  // only on the detailed record (GET /api/roms/{id})
    std::vector<RomState> userStates;  // only on the detailed record

    std::string title() const;
    // The best cover the server has: its own resized copies first, then the provider's.
    std::string coverPath(bool large) const;
};

struct RomPage {
    std::vector<Rom> items;
    int total = -1;
};

struct User {
    int id = 0;
    std::string username;
};

struct DeviceAuthInit {
    std::string deviceCode;
    std::string userCode;
    std::string verificationPath;
    std::string verificationPathComplete;
    int expiresIn = 600;
    int interval = 5;
};

// Streaming (RomM 5.4.1 /api/streaming/...)

struct StreamContainer {
    std::string platform;  // platform slug
    std::string label;     // "DuckStation", "RA Snes9x"
    std::string emulator;  // "retroarch", "duckstation", ...
};

struct StreamingConfig {
    bool enabled = false;
    std::vector<StreamContainer> containers;

    bool available() const { return enabled && !containers.empty(); }
    const StreamContainer* containerFor(const std::string& slug) const;
};

struct LaunchingSession {
    std::string platform;
    std::string container;
    std::string label;
    std::string romName;
    std::string claimedAt;
};

struct SessionStatus {
    std::string status;  // "active" while the game runs
    std::string extractionPhase;
    std::string host;  // the room URL, once the game is up
    std::string endedBy;
    std::string reason;

    bool active() const { return status == "active"; }
};

struct SaveAndExitResponse {
    std::string status;
    bool saved = false;
    bool released = false;
};

// The `detail` of a 409 from a session claim.
struct ContainerBusy {
    std::string message;
    bool draining = false;
    std::string romName;
};

namespace Models {

Platform platform(const Json& j);
Rom rom(const Json& j);
RomPage romPage(const Json& j);
User user(const Json& j);
DeviceAuthInit deviceAuthInit(const Json& j);
StreamingConfig streamingConfig(const Json& j);
LaunchingSession launchingSession(const Json& j);
SessionStatus sessionStatus(const Json& j);
SaveAndExitResponse saveAndExit(const Json& j);
// From a 409 body; the message falls back to a plain-string detail.
ContainerBusy containerBusy(const std::string& body);
// State ids the stream can resume as they are (GET /api/streaming/states/{id} `native`).
std::vector<int> nativeStates(const Json& j);

// FastAPI error body: `detail` as text ("" when absent or structured).
std::string errorDetail(const std::string& body);

}  // namespace Models
