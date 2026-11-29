#include "install/SwitchInstall.hpp"

#include <cstdio>

#include "app/Settings.hpp"
#include "app/Storage.hpp"
#include "core/InstallPlan.hpp"
#include "core/LocalFiles.hpp"
#include "install/Source.hpp"

namespace SwitchInstall {

namespace {

// When the server ignores Range: download the whole file, install from it, delete it.
std::vector<InstalledTitle> installFromCopy(const Http::Request& req, const RomFile& file, InstallTarget target,
                                            InstallProgress& progress) {
    std::string dir = Settings::folder() + "/tmp";
    Storage::makeDirs(dir);
    std::string path = dir + "/" + LocalFiles::safeFileName(file.fileName);
    progress.setStep("Downloading first (this server can't stream installs)");
    progress.done = 0;
    progress.total = file.sizeBytes;
    Http::Response res = Http::download(req, path, [&progress](int64_t now, int64_t total) {
        progress.done = now;
        if (total > 0) progress.total = total;
        return !progress.cancel.load();
    });
    if (progress.cancel) throw ApiException(ApiError::unexpected("Install cancelled."));
    if (!res.transportOk()) throw ApiException(ApiError::network(res.transportError));
    if (!res.ok()) throw ApiException(ApiError::http(res.code, Models::errorDetail(res.body)));
    progress.done = 0;
    progress.total = 0;
    try {
        FileSource source(path);
        auto titles = Installer::installFile(source, file.fileName, target, progress);
        std::remove(path.c_str());
        return titles;
    } catch (...) {
        std::remove(path.c_str());
        throw;
    }
}

}  // namespace

std::vector<InstalledTitle> installRom(const RommClient& client, const Rom& rom, InstallTarget target,
                                       InstallProgress& progress) {
    auto files = InstallPlan::filesToInstall(rom);
    if (files.empty()) throw ApiException(ApiError::unexpected("This game has no NSP, NSZ, XCI or XCZ file to install."));
    progress.fileCount = static_cast<int>(files.size());
    std::vector<InstalledTitle> all;
    for (size_t i = 0; i < files.size(); ++i) {
        const RomFile& file = files[i];
        progress.fileIndex = static_cast<int>(i + 1);
        progress.done = 0;
        progress.total = 0;
        Http::Request req;
        req.url = file.id > 0 ? client.romFileUrl(file) : client.romContentUrl(rom);
        req.headers = client.headersFor(req.url);
        std::vector<InstalledTitle> titles;
        try {
            HttpSource source(req.url, req.headers, static_cast<uint64_t>(file.sizeBytes));
            titles = Installer::installFile(source, file.fileName, target, progress);
        } catch (const RangeUnsupported&) {
            titles = installFromCopy(req, file, target, progress);
        }
        all.insert(all.end(), titles.begin(), titles.end());
    }
    return all;
}

}  // namespace SwitchInstall

InstallRecords::InstallRecords(std::string path) : path_(std::move(path)) {
    auto text = Storage::readText(path_);
    if (!text) return;
    Json j = Json::parse(*text, nullptr, false);
    if (!j.is_object() || !j.contains("installs") || !j["installs"].is_array()) return;
    for (const auto& r : j["installs"]) {
        if (!r.is_object()) continue;
        Record rec{r.value("server", ""), r.value("rom_id", 0), r.value("application_id", static_cast<uint64_t>(0))};
        if (rec.romId > 0 && rec.applicationId != 0) records_.push_back(rec);
    }
}

uint64_t InstallRecords::applicationFor(const std::string& server, int romId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& r : records_) {
        if (r.server == server && r.romId == romId) return r.applicationId;
    }
    return 0;
}

void InstallRecords::add(const std::string& server, int romId, uint64_t applicationId) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& r : records_) {
        if (r.server == server && r.romId == romId) {
            r.applicationId = applicationId;
            save();
            return;
        }
    }
    records_.push_back({server, romId, applicationId});
    save();
}

void InstallRecords::remove(const std::string& server, int romId) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = records_.begin(); it != records_.end(); ++it) {
        if (it->server == server && it->romId == romId) {
            records_.erase(it);
            save();
            return;
        }
    }
}

void InstallRecords::save() const {
    Json list = Json::array();
    for (const auto& r : records_)
        list.push_back({{"server", r.server}, {"rom_id", r.romId}, {"application_id", r.applicationId}});
    Storage::writeTextAtomic(path_, Json{{"installs", list}}.dump(2));
}
