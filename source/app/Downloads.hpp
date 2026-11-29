#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/Models.hpp"
#include "romm/RommClient.hpp"

// A game downloaded to the SD card.
struct LocalGame {
    std::string server;
    int romId = 0;
    std::string title;
    std::string root;    // the file, or the folder of a multi-file game: what "Delete" removes
    std::string launch;  // the file RetroArch opens
    int64_t bytes = 0;
};

// Live state of one download, shared between the worker and the screen.
struct DownloadProgress {
    enum Phase { Downloading = 0, Unpacking = 1 };
    std::atomic<int> phase{Downloading};
    std::atomic<int64_t> done{0};
    std::atomic<int64_t> total{0};
    std::atomic<bool> cancel{false};
};

// Downloaded games and their manifest (sdmc:/switch/RommSwitch/downloads.json). Games go to
// <romsDir>/<platform folder>/<file name>; RommSwitch only ever deletes what it downloaded.
class Downloads {
public:
    Downloads(std::string manifestPath, std::string romsDir);

    std::optional<LocalGame> find(const std::string& server, int romId) const;
    // Manifest only, no SD card access: cheap enough to call for every card every frame.
    bool has(const std::string& server, int romId) const;
    std::vector<LocalGame> all(const std::string& server) const;
    int64_t totalBytes(const std::string& server) const;

    void remove(const std::string& server, int romId);
    void removeAll(const std::string& server);

    // Blocking, on a worker thread. `rom` must be the detailed record (GET /api/roms/{id}).
    // Throws ApiException (also for cancel and disk errors, with a readable message).
    LocalGame download(const RommClient& client, const Rom& rom, DownloadProgress& progress);

private:
    void load();
    void save() const;  // caller holds mutex_
    std::string targetBase(const Rom& rom) const;

    std::string manifestPath_;
    std::string romsDir_;
    mutable std::mutex mutex_;
    std::vector<LocalGame> games_;
};
