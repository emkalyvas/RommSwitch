#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "core/Models.hpp"
#include "install/Installer.hpp"
#include "romm/RommClient.hpp"

// Installing a RomM Switch game: every file in order (base, updates, DLC), streamed from
// the server with Range requests, or downloaded to the SD card first when the server
// can't serve ranges.
namespace SwitchInstall {

// Blocking, on a worker thread. Throws ApiException.
std::vector<InstalledTitle> installRom(const RommClient& client, const Rom& rom, InstallTarget target,
                                       InstallProgress& progress);

}  // namespace SwitchInstall

// Which RomM games RommSwitch installed, and as which application
// (sdmc:/switch/RommSwitch/installs.json), so the game page can offer Uninstall.
class InstallRecords {
public:
    explicit InstallRecords(std::string path);

    // The application id recorded for this game, or 0.
    uint64_t applicationFor(const std::string& server, int romId) const;
    void add(const std::string& server, int romId, uint64_t applicationId);
    void remove(const std::string& server, int romId);

private:
    struct Record {
        std::string server;
        int romId = 0;
        uint64_t applicationId = 0;
    };
    void save() const;

    std::string path_;
    mutable std::mutex mutex_;
    std::vector<Record> records_;
};
