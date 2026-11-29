#include "app/Downloads.hpp"

#include <dirent.h>
#include <unzip.h>

#include <cstdio>
#include <memory>

#include "app/Storage.hpp"
#include "core/LocalFiles.hpp"

namespace {

[[noreturn]] void fail(const std::string& message) { throw ApiException(ApiError::unexpected(message)); }

std::string folderFor(const Rom& rom) {
    // RomM's folder name for the system mirrors the server's library layout.
    const std::string& slug = !rom.platformFsSlug.empty() ? rom.platformFsSlug : rom.platformSlug;
    return LocalFiles::safeFileName(slug.empty() ? "unknown" : slug);
}

std::vector<LocalFiles::Candidate> listFiles(const std::string& root, const std::string& rel = "") {
    std::vector<LocalFiles::Candidate> out;
    std::string dirPath = rel.empty() ? root : root + "/" + rel;
    if (DIR* dir = opendir(dirPath.c_str())) {
        while (dirent* e = readdir(dir)) {
            std::string name = e->d_name;
            if (name == "." || name == "..") continue;
            std::string childRel = rel.empty() ? name : rel + "/" + name;
            std::string full = root + "/" + childRel;
            if (Storage::isDirectory(full)) {
                auto inner = listFiles(root, childRel);
                out.insert(out.end(), inner.begin(), inner.end());
            } else {
                out.push_back({childRel, Storage::sizeOf(full)});
            }
        }
        closedir(dir);
    }
    return out;
}

void unpack(const std::string& zipPath, const std::string& dest, DownloadProgress& progress) {
    std::unique_ptr<void, int (*)(unzFile)> zf(unzOpen64(zipPath.c_str()), unzClose);
    if (!zf) fail("The server's archive for this game couldn't be opened.");

    // First pass: total size, for the progress bar.
    int64_t total = 0;
    for (int rc = unzGoToFirstFile(zf.get()); rc == UNZ_OK; rc = unzGoToNextFile(zf.get())) {
        unz_file_info64 info;
        if (unzGetCurrentFileInfo64(zf.get(), &info, nullptr, 0, nullptr, 0, nullptr, 0) == UNZ_OK)
            total += static_cast<int64_t>(info.uncompressed_size);
    }
    progress.phase = DownloadProgress::Unpacking;
    progress.done = 0;
    progress.total = total;

    std::vector<char> buffer(512 * 1024);
    for (int rc = unzGoToFirstFile(zf.get()); rc == UNZ_OK; rc = unzGoToNextFile(zf.get())) {
        if (progress.cancel) fail("Download cancelled.");
        char name[1024];
        unz_file_info64 info;
        if (unzGetCurrentFileInfo64(zf.get(), &info, name, sizeof name, nullptr, 0, nullptr, 0) != UNZ_OK)
            fail("The server's archive for this game is damaged.");
        std::string entry = name;
        if (!entry.empty() && entry.back() == '/') continue;  // folders are created on demand
        auto rel = LocalFiles::safeEntryPath(entry);
        if (!rel) continue;  // unsafe or metadata: skip
        std::string out = dest + "/" + *rel;
        if (!Storage::makeDirs(Storage::parentOf(out))) fail("Couldn't create a folder on the SD card.");
        if (unzOpenCurrentFile(zf.get()) != UNZ_OK) fail("The server's archive for this game is damaged.");
        FILE* f = std::fopen(out.c_str(), "wb");
        if (!f) {
            unzCloseCurrentFile(zf.get());
            fail("Couldn't write to the SD card.");
        }
        std::setvbuf(f, nullptr, _IOFBF, 1024 * 1024);
        int n;
        bool ok = true;
        while ((n = unzReadCurrentFile(zf.get(), buffer.data(), static_cast<unsigned>(buffer.size()))) > 0) {
            if (std::fwrite(buffer.data(), 1, n, f) != static_cast<size_t>(n)) {
                ok = false;
                break;
            }
            progress.done += n;
            if (progress.cancel) break;
        }
        bool closed = std::fclose(f) == 0;
        unzCloseCurrentFile(zf.get());
        if (progress.cancel) fail("Download cancelled.");
        if (n < 0) fail("The server's archive for this game is damaged.");
        if (!ok || !closed) fail("Couldn't write the game to the SD card. Is it full?");
    }
}

}  // namespace

Downloads::Downloads(std::string manifestPath, std::string romsDir)
    : manifestPath_(std::move(manifestPath)), romsDir_(std::move(romsDir)) {
    load();
}

void Downloads::load() {
    auto text = Storage::readText(manifestPath_);
    if (!text) return;
    Json j = Json::parse(*text, nullptr, false);
    if (!j.is_object() || !j.contains("games") || !j["games"].is_array()) return;
    for (const auto& g : j["games"]) {
        if (!g.is_object()) continue;
        LocalGame game;
        game.server = g.value("server", "");
        game.romId = g.value("rom_id", 0);
        game.title = g.value("title", "");
        game.root = g.value("root", "");
        game.launch = g.value("launch", "");
        game.bytes = g.value("bytes", static_cast<int64_t>(0));
        if (game.romId > 0 && !game.root.empty() && !game.launch.empty()) games_.push_back(std::move(game));
    }
}

void Downloads::save() const {
    Json list = Json::array();
    for (const auto& g : games_) {
        list.push_back({{"server", g.server},
                        {"rom_id", g.romId},
                        {"title", g.title},
                        {"root", g.root},
                        {"launch", g.launch},
                        {"bytes", g.bytes}});
    }
    Storage::writeTextAtomic(manifestPath_, Json{{"games", list}}.dump(2));
}

std::optional<LocalGame> Downloads::find(const std::string& server, int romId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& g : games_) {
        if (g.server == server && g.romId == romId) {
            // Deleted by hand from the SD card: treat as not downloaded.
            if (!Storage::exists(g.launch)) return std::nullopt;
            return g;
        }
    }
    return std::nullopt;
}

bool Downloads::has(const std::string& server, int romId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& g : games_) {
        if (g.server == server && g.romId == romId) return true;
    }
    return false;
}

std::vector<LocalGame> Downloads::all(const std::string& server) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<LocalGame> out;
    for (const auto& g : games_) {
        if (g.server == server) out.push_back(g);
    }
    return out;
}

int64_t Downloads::totalBytes(const std::string& server) const {
    int64_t total = 0;
    for (const auto& g : all(server)) total += g.bytes;
    return total;
}

void Downloads::remove(const std::string& server, int romId) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = games_.begin(); it != games_.end(); ++it) {
        if (it->server == server && it->romId == romId) {
            Storage::removeTree(it->root);
            games_.erase(it);
            save();
            return;
        }
    }
}

void Downloads::removeAll(const std::string& server) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = games_.begin(); it != games_.end();) {
        if (it->server == server) {
            Storage::removeTree(it->root);
            it = games_.erase(it);
        } else {
            ++it;
        }
    }
    save();
}

// The local name: a single file kept in a folder on the server ("has_nested_single_file")
// is served as that file, so it is saved under the file's own name, extension included.
static std::string localName(const Rom& rom) {
    if (!rom.hasMultipleFiles && rom.files.size() == 1 && !rom.files.front().fileName.empty())
        return LocalFiles::safeFileName(rom.files.front().fileName);
    return LocalFiles::safeFileName(rom.fsName);
}

std::string Downloads::targetBase(const Rom& rom) const {
    std::string dir = romsDir_ + "/" + folderFor(rom);
    std::string base = dir + "/" + localName(rom);
    // Never overwrite (or later delete) a file the player put there themselves.
    bool ours = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& g : games_) ours = ours || g.root == base;
    }
    if (!ours && Storage::exists(base)) {
        std::string name = localName(rom);
        auto dot = name.rfind('.');
        std::string tag = " [romm-" + std::to_string(rom.id) + "]";
        if (rom.hasMultipleFiles || dot == std::string::npos || dot == 0) {
            base = dir + "/" + name + tag;
        } else {
            base = dir + "/" + name.substr(0, dot) + tag + name.substr(dot);
        }
    }
    return base;
}

LocalGame Downloads::download(const RommClient& client, const Rom& rom, DownloadProgress& progress) {
    if (rom.fsName.empty()) fail("The server didn't say which file this game is.");
    std::string base = targetBase(rom);
    if (!Storage::makeDirs(Storage::parentOf(base))) fail("Couldn't create " + Storage::parentOf(base) + " on the SD card.");

    // Multi-file games (folders, multi-disc) come as one zip and are unpacked.
    std::string part = base + (rom.hasMultipleFiles ? ".zip.part" : ".part");
    Http::Request req;
    req.url = client.romContentUrl(rom);
    req.headers = client.headersFor(req.url);
    progress.phase = DownloadProgress::Downloading;
    progress.total = rom.fsSizeBytes;
    Http::Response res = Http::download(req, part, [&progress](int64_t now, int64_t total) {
        progress.done = now;
        if (total > 0) progress.total = total;
        return !progress.cancel.load();
    });
    if (progress.cancel) {
        std::remove(part.c_str());
        fail("Download cancelled.");
    }
    if (!res.transportOk()) {
        std::remove(part.c_str());
        if (res.transportError.find("rit") != std::string::npos)  // "Failure writing output..."
            fail("Couldn't write the game to the SD card. Is it full?");
        throw ApiException(ApiError::network(res.transportError));
    }
    if (!res.ok()) {
        if (res.code == 401) throw ApiException(ApiError::unauthorized());
        throw ApiException(ApiError::http(res.code, Models::errorDetail(res.body)));
    }

    LocalGame game;
    game.server = client.server();
    game.romId = rom.id;
    game.title = rom.title();
    if (rom.hasMultipleFiles) {
        Storage::removeTree(base);
        try {
            unpack(part, base, progress);
        } catch (...) {
            std::remove(part.c_str());
            Storage::removeTree(base);
            throw;
        }
        std::remove(part.c_str());
        auto launch = LocalFiles::chooseLaunchFile(listFiles(base));
        if (!launch) {
            Storage::removeTree(base);
            fail("This game's files don't include anything RetroArch can open.");
        }
        game.root = base;
        game.launch = base + "/" + *launch;
    } else {
        std::remove(base.c_str());
        if (std::rename(part.c_str(), base.c_str()) != 0) {
            std::remove(part.c_str());
            fail("Couldn't save the game on the SD card.");
        }
        game.root = base;
        game.launch = base;
    }
    game.bytes = Storage::sizeOf(game.root);

    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = games_.begin(); it != games_.end();) {
        it = (it->server == game.server && it->romId == game.romId) ? games_.erase(it) : it + 1;
    }
    games_.push_back(game);
    save();
    return game;
}
