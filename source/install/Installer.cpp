#include "install/Installer.hpp"

#include <switch.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>

#include "core/ApiError.hpp"
#include "core/Dates.hpp"
#include "core/SwitchFormats.hpp"
#include "install/NxServices.hpp"

namespace SF = SwitchFormats;

namespace {

[[noreturn]] void fail(const std::string& message) { throw ApiException(ApiError::unexpected(message)); }

void check(Result rc, const char* what) {
    if (R_FAILED(rc)) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "%s failed (error 2%03u-%04u).", what, R_MODULE(rc), R_DESCRIPTION(rc));
        fail(buf);
    }
}

NcmStorageId storageOf(InstallTarget t) { return t == InstallTarget::SdCard ? NcmStorageId_SdCard : NcmStorageId_BuiltInUser; }

NcmContentId toNcm(const SF::ContentId& id) {
    NcmContentId out;
    std::memcpy(out.c, id.data(), 16);
    return out;
}

// Initializes ncm, ns and es for one install and closes them again, whatever happens.
struct Services {
    Services() {
        check(ncmInitialize(), "Opening the content manager");
        if (R_FAILED(nsInitialize())) {
            ncmExit();
            fail("Opening the application manager failed.");
        }
        if (R_FAILED(esxInitialize())) {
            nsExit();
            ncmExit();
            fail("Opening the ticket service failed. Is this console running Atmosphère?");
        }
    }
    ~Services() {
        esxExit();
        nsExit();
        ncmExit();
    }
};

// Writes an NCA into a placeholder in large chunks: each write is an IPC round trip.
class PlaceholderWriter {
public:
    PlaceholderWriter(NcmContentStorage* cs, NcmPlaceHolderId ph) : cs_(cs), ph_(ph) { buf_.reserve(CHUNK); }

    void write(const uint8_t* data, size_t len) {
        while (len > 0) {
            size_t take = std::min(len, CHUNK - buf_.size());
            buf_.insert(buf_.end(), data, data + take);
            data += take;
            len -= take;
            if (buf_.size() == CHUNK) flush();
        }
    }

    void flush() {
        if (buf_.empty()) return;
        check(ncmContentStorageWritePlaceHolder(cs_, &ph_, offset_, buf_.data(), buf_.size()),
              "Writing to the SD card or system memory");
        offset_ += buf_.size();
        buf_.clear();
    }

    uint64_t written() const { return offset_ + buf_.size(); }

private:
    static constexpr size_t CHUNK = 4 * 1024 * 1024;
    NcmContentStorage* cs_;
    NcmPlaceHolderId ph_;
    std::vector<uint8_t> buf_;
    uint64_t offset_ = 0;
};

class TitleInstall {
public:
    TitleInstall(Source& src, InstallTarget target, InstallProgress& progress)
        : src_(src), target_(target), storage_(storageOf(target)), progress_(progress) {
        check(ncmOpenContentStorage(&cs_, storage_), "Opening the content storage");
        if (R_FAILED(ncmOpenContentMetaDatabase(&db_, storage_))) {
            ncmContentStorageClose(&cs_);
            fail("Opening the content database failed.");
        }
    }

    ~TitleInstall() {
        ncmContentMetaDatabaseClose(&db_);
        ncmContentStorageClose(&cs_);
    }

    std::vector<InstalledTitle> run(const std::vector<SF::Entry>& entries) {
        entries_ = entries;
        int64_t total = 0;
        for (const auto& e : entries_) {
            if (SF::endsWith(e.name, ".nca") || SF::endsWith(e.name, ".ncz") || SF::endsWith(e.name, ".tik") ||
                SF::endsWith(e.name, ".cert"))
                total += static_cast<int64_t>(e.size);
        }
        progress_.total += total;

        importTickets();

        std::vector<InstalledTitle> out;
        bool anyMeta = false;
        for (const auto& e : entries_) {
            if (!SF::endsWith(e.name, ".cnmt.nca") && !SF::endsWith(e.name, ".cnmt.ncz")) continue;
            anyMeta = true;
            out.push_back(installTitle(e));
        }
        if (!anyMeta) fail("This file has no content meta, so it isn't an installable Switch title.");
        return out;
    }

private:
    const SF::Entry* find(const std::string& name) const {
        for (const auto& e : entries_) {
            if (e.name.size() == name.size() && SF::endsWith(e.name, name)) return &e;
        }
        return nullptr;
    }

    void importTickets() {
        for (const auto& e : entries_) {
            if (!SF::endsWith(e.name, ".tik")) continue;
            const SF::Entry* cert = find(e.name.substr(0, e.name.size() - 4) + ".cert");
            if (!cert) fail("The ticket " + e.name + " has no certificate next to it.");
            progress_.setStep("Importing ticket");
            auto tik = src_.read(e.offset, static_cast<size_t>(e.size));
            auto crt = src_.read(cert->offset, static_cast<size_t>(cert->size));
            check(esxImportTicket(tik.data(), tik.size(), crt.data(), crt.size()), "Importing the ticket");
            progress_.done += static_cast<int64_t>(e.size + cert->size);
        }
    }

    // Writes one NCA (or NCZ) entry and registers it under `id`.
    void installNca(const SF::Entry& e, const SF::ContentId& id, uint64_t ncaSize) {
        if (progress_.cancel) fail("Install cancelled.");
        NcmContentId cid = toNcm(id);
        NcmPlaceHolderId ph;
        std::memcpy(ph.uuid.uuid, id.data(), 16);
        ncmContentStorageDeletePlaceHolder(&cs_, &ph);  // a leftover from an interrupted install
        check(ncmContentStorageCreatePlaceHolder(&cs_, &cid, &ph, static_cast<s64>(ncaSize)), "Making room for the game");
        placeholders_.push_back(ph);

        PlaceholderWriter writer(&cs_, ph);
        bool compressed = SF::endsWith(e.name, ".ncz");
        std::unique_ptr<SF::NczDecoder> ncz;
        if (compressed) {
            ncz = std::make_unique<SF::NczDecoder>(
                [&writer](const uint8_t* d, size_t n, uint64_t) { writer.write(d, n); },
                [](uint8_t* d, size_t n, uint64_t offset, const SF::NczSection& s) {
                    // AES-128-CTR from the block that holds `offset`, skipping into it.
                    auto ctr = SF::ctrForOffset(s.counter, offset & ~uint64_t(0xF));
                    Aes128CtrContext ctx;
                    aes128CtrContextCreate(&ctx, s.key.data(), ctr.data());
                    if (size_t skip = offset & 0xF) {
                        uint8_t pad[16] = {0};
                        aes128CtrCrypt(&ctx, pad, pad, skip);
                    }
                    aes128CtrCrypt(&ctx, d, d, n);
                });
        }
        // The sink runs inside curl's C callback: an exception must not cross it, so it is
        // caught here and re-thrown once the transfer has stopped.
        std::exception_ptr failure;
        bool complete = src_.stream(e.offset, e.size, [&](const uint8_t* d, size_t n) {
            if (progress_.cancel) return false;
            try {
                if (ncz) {
                    ncz->feed(d, n);
                } else {
                    writer.write(d, n);
                }
            } catch (...) {
                failure = std::current_exception();
                return false;
            }
            progress_.done += static_cast<int64_t>(n);
            return true;
        });
        if (failure) {
            try {
                std::rethrow_exception(failure);
            } catch (const ApiException&) {
                throw;
            } catch (const std::exception& ex) {
                fail(std::string("The game file is damaged: ") + ex.what());
            }
        }
        if (!complete || progress_.cancel) fail("Install cancelled.");
        if (ncz) ncz->finish();
        writer.flush();
        if (writer.written() != ncaSize) fail("A part of the game came out the wrong size. The file may be damaged.");

        bool has = false;
        if (R_SUCCEEDED(ncmContentStorageHas(&cs_, &has, &cid)) && has) ncmContentStorageDelete(&cs_, &cid);
        check(ncmContentStorageRegister(&cs_, &cid, &ph), "Registering the game data");
        placeholders_.pop_back();
        registered_.push_back(cid);
    }

    std::vector<uint8_t> readCnmt(const SF::ContentId& id) {
        NcmContentId cid = toNcm(id);
        char path[FS_MAX_PATH] = {0};
        check(ncmContentStorageGetPath(&cs_, path, sizeof path, &cid), "Finding the content meta");
        FsFileSystem fs;
        check(fsOpenFileSystemWithId(&fs, 0, FsFileSystemType_ContentMeta, path, FsContentAttributes_All),
              "Opening the content meta");
        std::vector<uint8_t> bytes;
        FsDir dir;
        Result rc = fsFsOpenDirectory(&fs, "/", FsDirOpenMode_ReadFiles, &dir);
        std::string name;
        if (R_SUCCEEDED(rc)) {
            FsDirectoryEntry entries[16];
            s64 count = 0;
            if (R_SUCCEEDED(fsDirRead(&dir, &count, 16, entries))) {
                for (s64 i = 0; i < count; ++i) {
                    if (SF::endsWith(entries[i].name, ".cnmt")) name = entries[i].name;
                }
            }
            fsDirClose(&dir);
        }
        if (!name.empty()) {
            FsFile file;
            std::string filePath = "/" + name;
            if (R_SUCCEEDED(fsFsOpenFile(&fs, filePath.c_str(), FsOpenMode_Read, &file))) {
                s64 size = 0;
                fsFileGetSize(&file, &size);
                bytes.resize(static_cast<size_t>(size));
                u64 read = 0;
                if (R_FAILED(fsFileRead(&file, 0, bytes.data(), bytes.size(), FsReadOption_None, &read)) ||
                    read != bytes.size())
                    bytes.clear();
                fsFileClose(&file);
            }
        }
        fsFsClose(&fs);
        if (bytes.empty()) fail("Couldn't read the game's content meta. Are sigpatches installed?");
        return bytes;
    }

    InstalledTitle installTitle(const SF::Entry& metaEntry) {
        auto metaId = SF::contentIdFromName(metaEntry.name);
        if (!metaId) fail("Unexpected content meta name: " + metaEntry.name);
        if (SF::endsWith(metaEntry.name, ".ncz")) fail("Compressed content meta isn't supported.");

        progress_.setStep("Installing content meta");
        installNca(metaEntry, *metaId, metaEntry.size);
        auto cnmt = SF::parseCnmt(readCnmt(*metaId));
        if (!cnmt) fail("The game's content meta is damaged.");

        int64_t free = Installer::freeSpace(target_);
        if (free >= 0 && static_cast<uint64_t>(free) < cnmt->installSize()) {
            fail("Not enough space: this needs " + Dates::formatSize(static_cast<int64_t>(cnmt->installSize())) +
                 " and " + std::string(target_ == InstallTarget::SdCard ? "the SD card" : "system memory") + " has " +
                 Dates::formatSize(free) + " free.");
        }

        auto contents = cnmt->installable();
        int n = 0;
        for (const auto& c : contents) {
            ++n;
            static const char* TYPES[] = {"meta", "program", "data", "icon and name", "manual", "legal info"};
            progress_.setStep("Installing " + std::string(TYPES[c.type]) + " (" + std::to_string(n) + " of " +
                              std::to_string(contents.size()) + ")");
            std::string hex = SF::contentIdHex(c.id);
            const SF::Entry* e = find(hex + ".nca");
            if (!e) e = find(hex + ".ncz");
            if (!e) fail("The file is missing part of the game (" + hex + ").");
            installNca(*e, c.id, c.size);
        }

        progress_.setStep("Registering with the HOME Menu");
        SF::Content metaContent;
        metaContent.id = *metaId;
        metaContent.size = metaEntry.size;
        auto record = SF::installContentMeta(*cnmt, metaContent);
        NcmContentMetaKey key = {};
        key.id = cnmt->titleId;
        key.version = cnmt->version;
        key.type = cnmt->type;
        key.install_type = NcmContentInstallType_Full;
        check(ncmContentMetaDatabaseSet(&db_, &key, record.data(), record.size()), "Saving the content meta");
        check(ncmContentMetaDatabaseCommit(&db_), "Saving the content meta");
        registered_.clear();  // committed: keep it

        pushApplicationRecord(cnmt->applicationId(), key);
        return {cnmt->titleId, cnmt->applicationId(), cnmt->version, cnmt->type};
    }

    void pushApplicationRecord(uint64_t appId, const NcmContentMetaKey& key) {
        std::vector<NsxContentStorageRecord> records;
        s32 count = 0;
        if (R_SUCCEEDED(nsCountApplicationContentMeta(appId, &count)) && count > 0) {
            records.resize(static_cast<size_t>(count));
            s32 read = 0;
            if (R_FAILED(nsxListApplicationRecordContentMeta(0, appId, records.data(), records.size(), &read))) read = 0;
            records.resize(static_cast<size_t>(std::max(0, read)));
        }
        // An older version of the same title (e.g. a previous update) is replaced.
        records.erase(std::remove_if(records.begin(), records.end(),
                                     [&](const NsxContentStorageRecord& r) { return r.key.id == key.id; }),
                      records.end());
        NsxContentStorageRecord mine = {};
        mine.key = key;
        mine.storage_id = static_cast<u8>(storage_);
        records.push_back(mine);
        nsxDeleteApplicationRecord(appId);  // may not exist yet
        check(nsxPushApplicationRecord(appId, 0x3, records.data(), records.size()), "Adding the game to the HOME Menu");
    }

public:
    // Undo an install that stopped before its content meta was committed.
    void rollback() {
        for (auto& ph : placeholders_) ncmContentStorageDeletePlaceHolder(&cs_, &ph);
        for (auto& cid : registered_) ncmContentStorageDelete(&cs_, &cid);
        placeholders_.clear();
        registered_.clear();
    }

private:
    Source& src_;
    InstallTarget target_;
    NcmStorageId storage_;
    InstallProgress& progress_;
    NcmContentStorage cs_;
    NcmContentMetaDatabase db_;
    std::vector<SF::Entry> entries_;
    std::vector<NcmPlaceHolderId> placeholders_;
    std::vector<NcmContentId> registered_;
};

std::vector<SF::Entry> listEntries(Source& src, const std::string& fileName) {
    auto kind = SF::kindOf(fileName);
    if (kind == SF::ContainerKind::Pfs0) {
        auto head = src.read(0, 16);
        uint64_t size = SF::pfs0HeaderSize(head.data(), head.size());
        if (size == 0) fail("This isn't a valid NSP/NSZ file.");
        auto header = src.read(0, static_cast<size_t>(size));
        auto entries = SF::parsePfs0(header.data(), header.size(), 0);
        if (!entries) fail("This NSP/NSZ file's header is damaged.");
        return *entries;
    }
    if (kind == SF::ContainerKind::Xci) {
        auto head = src.read(0, 0x1200);
        auto root = SF::parseXciHeader(head.data(), head.size());
        if (!root) fail("This isn't a valid XCI/XCZ file.");
        auto rootHeader = src.read(root->offset, static_cast<size_t>(root->headerSize));
        auto partitions = SF::parseHfs0(rootHeader.data(), rootHeader.size(), root->offset);
        if (!partitions) fail("This XCI file's partition table is damaged.");
        for (const auto& p : *partitions) {
            if (p.name != "secure") continue;
            auto h = src.read(p.offset, 16);
            uint64_t size = SF::hfs0HeaderSize(h.data(), h.size());
            if (size == 0) fail("This XCI file's secure partition is damaged.");
            auto header = src.read(p.offset, static_cast<size_t>(size));
            auto entries = SF::parseHfs0(header.data(), header.size(), p.offset);
            if (!entries) fail("This XCI file's secure partition is damaged.");
            return *entries;
        }
        fail("This XCI file has no secure partition.");
    }
    fail("RommSwitch can install NSP, NSZ, XCI and XCZ files only.");
}

}  // namespace

namespace Installer {

std::vector<InstalledTitle> installFile(Source& source, const std::string& fileName, InstallTarget target,
                                        InstallProgress& progress) {
    progress.setStep("Reading the file");
    // Reading the header first means a server without Range support fails here, before
    // anything has been written.
    auto entries = listEntries(source, fileName);
    Services services;
    TitleInstall install(source, target, progress);
    try {
        return install.run(entries);
    } catch (...) {
        install.rollback();
        throw;
    }
}

int64_t freeSpace(InstallTarget target) {
    if (R_FAILED(ncmInitialize())) return -1;
    int64_t out = -1;
    NcmContentStorage cs;
    if (R_SUCCEEDED(ncmOpenContentStorage(&cs, storageOf(target)))) {
        s64 size = 0;
        if (R_SUCCEEDED(ncmContentStorageGetFreeSpaceSize(&cs, &size))) out = size;
        ncmContentStorageClose(&cs);
    }
    ncmExit();
    return out;
}

bool isInstalled(uint64_t applicationId) {
    if (applicationId == 0 || R_FAILED(nsInitialize())) return false;
    s32 count = 0;
    bool installed = R_SUCCEEDED(nsCountApplicationContentMeta(applicationId, &count)) && count > 0;
    nsExit();
    return installed;
}

std::string uninstall(uint64_t applicationId) {
    if (R_FAILED(nsInitialize())) return "Opening the application manager failed.";
    Result rc = nsDeleteApplicationCompletely(applicationId);
    nsExit();
    if (R_FAILED(rc)) {
        char buf[96];
        std::snprintf(buf, sizeof buf, "Uninstalling failed (error 2%03u-%04u).", R_MODULE(rc), R_DESCRIPTION(rc));
        return buf;
    }
    return "";
}

uint64_t parseTitleId(const std::string& hex) {
    if (hex.size() != 16) return 0;
    uint64_t v = 0;
    for (char c : hex) {
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= static_cast<uint64_t>(c - 'A' + 10);
        else return 0;
    }
    return v;
}

}  // namespace Installer
