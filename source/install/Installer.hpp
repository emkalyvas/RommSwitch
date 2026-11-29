#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "install/Source.hpp"

// Installs Switch titles (NSP, NSZ, XCI, XCZ) straight from a Source into the console's
// content storage, the way open-source installers do:
//   1. import tickets (.tik + .cert) with es,
//   2. for each content meta NCA: write it to a placeholder and register it, mount it to
//      read the .cnmt, then write and register every NCA it lists (NCZ is decompressed and
//      re-encrypted on the fly),
//   3. store the content meta in ncm's database,
//   4. add it to the application record, so the game shows on the HOME Menu.
//
// Needs sigpatches (Atmosphère) to launch what it installs, as every installer does.

struct InstallProgress {
    std::atomic<int> fileIndex{0};
    std::atomic<int> fileCount{0};
    std::atomic<int64_t> done{0};
    std::atomic<int64_t> total{0};
    std::atomic<bool> cancel{false};

    void setStep(const std::string& s) {
        std::lock_guard<std::mutex> lock(mutex_);
        step_ = s;
    }
    std::string step() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return step_;
    }

private:
    mutable std::mutex mutex_;
    std::string step_;
};

struct InstalledTitle {
    uint64_t titleId = 0;
    uint64_t applicationId = 0;
    uint32_t version = 0;
    uint8_t type = 0;  // 0x80 game, 0x81 update, 0x82 DLC
};

enum class InstallTarget { SdCard, System };

namespace Installer {

// Installs every title in one container file. Throws ApiException (or RangeUnsupported
// before anything is written, so the caller can retry from a local copy).
std::vector<InstalledTitle> installFile(Source& source, const std::string& fileName, InstallTarget target,
                                        InstallProgress& progress);

// Free space on the target, or -1 when unknown.
int64_t freeSpace(InstallTarget target);

// True when the HOME Menu has a record for this application.
bool isInstalled(uint64_t applicationId);

// Removes the application with its updates and DLC. "" on success.
std::string uninstall(uint64_t applicationId);

// "0100000000010000" -> id; 0 when it isn't one.
uint64_t parseTitleId(const std::string& hex);

}  // namespace Installer
