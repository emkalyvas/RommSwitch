// Host-side unit tests for RommSwitch's pure logic (no libnx, no SDL).
// Run with ./build.sh test (or make -C tests run).

#include <unistd.h>

#include <zstd.h>

#include <cstdio>
#include <cstring>
#include <deque>
#include <thread>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "app/Storage.hpp"
#include "core/Cores.hpp"
#include "core/InstallPlan.hpp"
#include "core/Selkies.hpp"
#include "core/StreamSession.hpp"
#include "core/SwitchFormats.hpp"
#include "core/WebSocket.hpp"
#include "core/Dates.hpp"
#include "core/LocalFiles.hpp"
#include "core/Models.hpp"
#include "core/Pairing.hpp"
#include "core/ServerUrl.hpp"

namespace {

int g_failures = 0;
int g_checks = 0;
std::vector<std::pair<std::string, std::function<void()>>>& tests() {
    static std::vector<std::pair<std::string, std::function<void()>>> t;
    return t;
}
struct Register {
    Register(const char* name, std::function<void()> fn) { tests().emplace_back(name, std::move(fn)); }
};

template <class A, class B>
void eq(const A& actual, const B& expected, const char* expr, int line) {
    ++g_checks;
    if (!(actual == expected)) {
        ++g_failures;
        std::printf("  line %d: %s\n", line, expr);
    }
}

#define TEST(name) \
    void name();   \
    Register reg_##name(#name, name); \
    void name()
#define EQ(a, b) eq((a), (b), #a " == " #b, __LINE__)
#define TRUE(a) eq(static_cast<bool>(a), true, #a, __LINE__)
#define FALSE(a) eq(static_cast<bool>(a), false, "!" #a, __LINE__)

std::string opt(const std::optional<std::string>& o) { return o ? *o : "<none>"; }

// ServerUrl

TEST(normalizeAddsHttpsAndDropsTrailingSlash) {
    EQ(opt(ServerUrl::normalize("games.example.com/")), "https://games.example.com");
    EQ(opt(ServerUrl::normalize("  Games.Example.COM  ")), "https://games.example.com");
}

TEST(normalizeKeepsSchemePortAndPath) {
    EQ(opt(ServerUrl::normalize("http://192.168.1.20:8080")), "http://192.168.1.20:8080");
    EQ(opt(ServerUrl::normalize("https://example.com/romm/")), "https://example.com/romm");
    EQ(opt(ServerUrl::normalize("HTTPS://example.com")), "https://example.com");
}

TEST(normalizeRejectsJunk) {
    EQ(opt(ServerUrl::normalize("")), "<none>");
    EQ(opt(ServerUrl::normalize("   ")), "<none>");
    EQ(opt(ServerUrl::normalize("ftp://example.com")), "<none>");
    EQ(opt(ServerUrl::normalize("https://")), "<none>");
    EQ(opt(ServerUrl::normalize("example.com?x=1")), "<none>");
    EQ(opt(ServerUrl::normalize("https://user@example.com")), "<none>");
    EQ(opt(ServerUrl::normalize("example.com:99999")), "<none>");
    EQ(opt(ServerUrl::normalize("exa mple.com")), "<none>");
}

TEST(originAndResolve) {
    EQ(ServerUrl::origin("https://example.com:8443/romm"), "https://example.com:8443");
    EQ(ServerUrl::resolve("https://example.com/romm", "/assets/x.png"), "https://example.com/assets/x.png");
    EQ(ServerUrl::resolve("https://example.com", "//cdn.example.net/a.png"), "https://cdn.example.net/a.png");
    EQ(ServerUrl::resolve("https://example.com", "http://other/a.png"), "http://other/a.png");
    EQ(ServerUrl::resolve("https://example.com", "pair?code=AB"), "https://example.com/pair?code=AB");
}

TEST(sameOriginComparesSchemeHostAndPort) {
    TRUE(ServerUrl::sameOrigin("https://a.com/x?y", "https://A.com"));
    FALSE(ServerUrl::sameOrigin("https://a.com", "http://a.com"));
    FALSE(ServerUrl::sameOrigin("https://a.com:444", "https://a.com"));
    FALSE(ServerUrl::sameOrigin("https://images.igdb.com/x.jpg", "https://a.com"));
    FALSE(ServerUrl::sameOrigin("not a url", "not a url"));
}

TEST(encodingAndSanitizing) {
    EQ(ServerUrl::encodeComponent("Zelda: A Link (USA).sfc"), "Zelda%3A%20A%20Link%20%28USA%29.sfc");
    EQ(ServerUrl::encodeComponent("a-b_c.d~"), "a-b_c.d~");
    EQ(ServerUrl::sanitize("https://h/a/big.png?ts=2026-03-29 17:01:05"), "https://h/a/big.png?ts=2026-03-29%2017:01:05");
    EQ(ServerUrl::sanitize("https://h/a%20b"), "https://h/a%20b");
}

// Models

TEST(parsesRomWithMissingAndNullFields) {
    Json j = Json::parse(R"({
        "id": 7, "platform_id": 3, "platform_slug": "snes", "platform_fs_slug": "sfc",
        "fs_name": "Super Metroid (USA).sfc", "name": null, "summary": null,
        "path_cover_small": "", "path_cover_large": null, "url_cover": "https://images.igdb.com/c.jpg",
        "metadatum": {"genres": ["Action", null], "first_release_date": 774057600000},
        "rom_user": {"last_played": "2026-11-01T10:00:00"},
        "has_multiple_files": false, "fs_size_bytes": 3145728,
        "files": [{"id": 1, "file_name": "Super Metroid (USA).sfc", "file_size_bytes": 3145728}],
        "unknown_field": {"nested": true}
    })");
    Rom r = Models::rom(j);
    EQ(r.id, 7);
    EQ(r.platformFsSlug, std::string("sfc"));
    EQ(r.title(), std::string("Super Metroid (USA)"));
    EQ(r.coverPath(false), std::string("https://images.igdb.com/c.jpg"));
    EQ(r.genres.size(), 1u);
    TRUE(r.firstReleaseDateMs.has_value());
    EQ(r.lastPlayed, std::string("2026-11-01T10:00:00"));
    EQ(r.files.size(), 1u);
    EQ(r.fsSizeBytes, 3145728);
}

TEST(romCoverPrefersServerCopies) {
    Rom r;
    r.pathCoverSmall = "/s.png";
    r.pathCoverLarge = "/l.png";
    r.urlCover = "https://x/c.jpg";
    EQ(r.coverPath(false), std::string("/s.png"));
    EQ(r.coverPath(true), std::string("/l.png"));
    r.pathCoverLarge = "  ";
    EQ(r.coverPath(true), std::string("/s.png"));
}

TEST(platformTitleSkipsBlankCustomName) {
    Platform p = Models::platform(Json::parse(R"({"id":1,"slug":"gba","name":"GBA","display_name":"Game Boy Advance","custom_name":""})"));
    EQ(p.title(), std::string("Game Boy Advance"));
    p.customName = "My GBA";
    EQ(p.title(), std::string("My GBA"));
}

TEST(romPageAndErrors) {
    RomPage page = Models::romPage(Json::parse(R"({"items":[{"id":1,"fs_name":"a.nes"},"junk"],"total":42})"));
    EQ(page.items.size(), 1u);
    EQ(page.total, 42);
    EQ(Models::errorDetail(R"({"detail":"authorization_pending"})"), std::string("authorization_pending"));
    EQ(Models::errorDetail(R"({"detail":{"message":"Busy"}})"), std::string("Busy"));
    EQ(Models::errorDetail("<html>502</html>"), std::string(""));
    EQ(Models::errorDetail(""), std::string(""));
}

// Dates

TEST(fromEpochMs) {
    auto d = Dates::fromEpochMs(774057600000);  // 1994-07-13 UTC
    EQ(d.year, 1994);
    EQ(d.month, 7);
    EQ(d.day, 13);
    auto e = Dates::fromEpochMs(-86400000);  // 1969-12-31
    EQ(e.year, 1969);
    EQ(e.day, 31);
}

TEST(anniversaryRules) {
    TRUE(!Dates::anniversaryFor({2026, 1, 1}).has_value());
    auto feb28 = Dates::anniversaryFor({2026, 2, 28});
    EQ(feb28->days.size(), 2u);
    EQ(feb28->days[1], std::string("2-29"));
    EQ(Dates::anniversaryFor({2028, 2, 28})->days.size(), 1u);
    auto nov29 = Dates::anniversaryFor({2026, 11, 29});
    EQ(nov29->days[0], std::string("11-29"));
    EQ(nov29->beforeYear, 2026);
}

TEST(yearsAgoAndFormatting) {
    EQ(Dates::yearsAgoLabel(774057600000, {2026, 7, 13}), std::string("32 years ago"));
    EQ(Dates::yearsAgoLabel(774057600000, {1995, 7, 12}), std::string("1 year ago"));
    EQ(Dates::yearsAgoLabel(std::nullopt, {2026, 1, 2}), std::string(""));
    EQ(Dates::formatDate(774057600000), std::string("13 Jul 1994"));
    EQ(Dates::formatSize(3145728), std::string("3 MB"));
    EQ(Dates::formatSize(1503238553), std::string("1.4 GB"));
    EQ(Dates::formatSize(2048), std::string("2 KB"));
}

// Cores

TEST(coresMatchSlugOrFolderName) {
    EQ(Cores::candidates("snes").front().id, std::string("snes9x"));
    EQ(Cores::candidates("", "genesis-slash-megadrive").front().id, std::string("genesis_plus_gx"));
    EQ(Cores::candidates("PSX").front().id, std::string("pcsx_rearmed"));
    TRUE(Cores::isPlayable("custom-thing", "gba"));
    FALSE(Cores::isPlayable("ps2", "ps2"));
    FALSE(Cores::isPlayable("switch"));
}

TEST(pickInstalledTakesFirstPresentCore) {
    std::set<std::string> present = {"sdmc:/retroarch/cores/fceumm_libretro_libnx.nro"};
    auto exists = [&](const std::string& p) { return present.count(p) > 0; };
    auto core = Cores::pickInstalled("nes", "", "sdmc:/retroarch/cores/", exists);
    TRUE(core.has_value());
    EQ(core->id, std::string("fceumm"));
    TRUE(!Cores::pickInstalled("snes", "", "sdmc:/retroarch/cores", exists).has_value());
}

// LocalFiles

TEST(safeFileNames) {
    EQ(LocalFiles::safeFileName("Zelda: Link's Awakening?.gb"), std::string("Zelda_ Link's Awakening_.gb"));
    EQ(LocalFiles::safeFileName("trailing. . "), std::string("trailing"));
    EQ(LocalFiles::safeFileName(".."), std::string("rom"));
    EQ(LocalFiles::safeFileName(""), std::string("rom"));
}

TEST(zipEntriesStayInside) {
    EQ(opt(LocalFiles::safeEntryPath("Game/Disc 1.cue")), "Game/Disc 1.cue");
    EQ(opt(LocalFiles::safeEntryPath("a\\b.bin")), "a/b.bin");
    EQ(opt(LocalFiles::safeEntryPath("../evil")), "<none>");
    EQ(opt(LocalFiles::safeEntryPath("a/../../evil")), "<none>");
    EQ(opt(LocalFiles::safeEntryPath("/abs/path")), "<none>");
    EQ(opt(LocalFiles::safeEntryPath("C:/win")), "<none>");
    EQ(opt(LocalFiles::safeEntryPath("__MACOSX/._x")), "<none>");
}

TEST(launchFilePrefersPlaylistsThenSheets) {
    using C = LocalFiles::Candidate;
    EQ(opt(LocalFiles::chooseLaunchFile({{"Game (Disc 1).cue", 1}, {"Game (Disc 1).bin", 600}, {"Game.m3u", 1}})),
       "Game.m3u");
    EQ(opt(LocalFiles::chooseLaunchFile({{"Track 01.bin", 500}, {"Game.cue", 1}})), "Game.cue");
    EQ(opt(LocalFiles::chooseLaunchFile({{"sub/b.cue", 1}, {"a.cue", 1}})), "a.cue");
    EQ(opt(LocalFiles::chooseLaunchFile({{"readme.txt", 9000}, {"game.chd", 10}})), "game.chd");
    EQ(opt(LocalFiles::chooseLaunchFile({{"readme.txt", 9000}, {"small.rom", 10}, {"big.rom", 20}})), "big.rom");
    EQ(opt(LocalFiles::chooseLaunchFile({C{"cover.png", 9000}})), "<none>");
}

TEST(withoutDevice) {
    EQ(LocalFiles::withoutDevice("sdmc:/roms/snes/a.sfc"), std::string("/roms/snes/a.sfc"));
    EQ(LocalFiles::withoutDevice("/roms/a.sfc"), std::string("/roms/a.sfc"));
}

// Pairing

TEST(pairingClassification) {
    using O = Pairing::Outcome;
    EQ(Pairing::classify(200, "", true), O::Approved);
    EQ(Pairing::classify(400, "authorization_pending", true), O::Pending);
    EQ(Pairing::classify(400, "slow_down", true), O::SlowDown);
    EQ(Pairing::classify(400, "access_denied", true), O::Denied);
    EQ(Pairing::classify(400, "expired_token", true), O::Expired);
    EQ(Pairing::classify(400, "other", true), O::Failed);
    EQ(Pairing::classify(429, "", true), O::Failed);
    EQ(Pairing::classify(0, "", false), O::Failed);
}

TEST(pairingBackoff) {
    using O = Pairing::Outcome;
    EQ(Pairing::nextIntervalMs(O::SlowDown, 5000), 10000);
    EQ(Pairing::nextIntervalMs(O::Failed, 5000), 10000);
    EQ(Pairing::nextIntervalMs(O::Failed, 20000), 30000);
    EQ(Pairing::nextIntervalMs(O::Pending, 5000), 5000);
    EQ(Pairing::startFailureMessage(ApiError::http(404, "")).find("RomM 5.1") != std::string::npos, true);
}

// Switch formats

namespace SF = SwitchFormats;

void le(std::vector<uint8_t>& v, uint64_t x, int bytes) {
    for (int i = 0; i < bytes; ++i) v.push_back(static_cast<uint8_t>(x >> (8 * i)));
}

// A PFS0 (entrySize 0x18) or HFS0 (0x40) header for the given files of the given sizes.
std::vector<uint8_t> table(const char* magic, size_t entrySize, const std::vector<std::pair<std::string, uint64_t>>& files) {
    std::string strings;
    std::vector<uint32_t> nameOffsets;
    for (const auto& f : files) {
        nameOffsets.push_back(static_cast<uint32_t>(strings.size()));
        strings += f.first;
        strings += '\0';
    }
    while (strings.size() % 4) strings += '\0';
    std::vector<uint8_t> v(magic, magic + 4);
    le(v, files.size(), 4);
    le(v, strings.size(), 4);
    le(v, 0, 4);
    uint64_t data = 0;
    for (size_t i = 0; i < files.size(); ++i) {
        le(v, data, 8);
        le(v, files[i].second, 8);
        le(v, nameOffsets[i], 4);
        v.resize(v.size() + entrySize - 20, 0);
        data += files[i].second;
    }
    v.insert(v.end(), strings.begin(), strings.end());
    return v;
}

TEST(pfs0Parsing) {
    auto h = table("PFS0", 0x18, {{"a.nca", 100}, {"b.tik", 0x2C0}});
    EQ(SF::pfs0HeaderSize(h.data(), 16), h.size());
    auto entries = SF::parsePfs0(h.data(), h.size(), 0);
    TRUE(entries.has_value());
    EQ(entries->size(), 2u);
    EQ((*entries)[0].name, std::string("a.nca"));
    EQ((*entries)[0].offset, h.size());
    EQ((*entries)[1].offset, h.size() + 100);
    EQ((*entries)[1].size, 0x2C0u);
    EQ(SF::pfs0HeaderSize(h.data(), 8), 0u);
    h[0] = 'X';
    TRUE(!SF::parsePfs0(h.data(), h.size(), 0).has_value());
}

TEST(xciAndHfs0Parsing) {
    std::vector<uint8_t> xci(0x200, 0);
    std::memcpy(&xci[0x100], "HEAD", 4);
    for (int i = 0; i < 8; ++i) xci[0x130 + i] = static_cast<uint8_t>(0xF000 >> (8 * i));
    xci[0x138] = 0x80;
    auto root = SF::parseXciHeader(xci.data(), xci.size());
    TRUE(root.has_value());
    EQ(root->offset, 0xF000u);
    EQ(root->headerSize, 0x80u);
    // Same header behind a 0x1000-byte key area.
    std::vector<uint8_t> keyed(0x1000, 0);
    keyed.insert(keyed.end(), xci.begin(), xci.end());
    EQ(SF::parseXciHeader(keyed.data(), keyed.size())->offset, 0x10000u);
    auto h = table("HFS0", 0x40, {{"update", 10}, {"secure", 20}});
    auto parts = SF::parseHfs0(h.data(), h.size(), 0xF000);
    EQ((*parts)[1].name, std::string("secure"));
    EQ((*parts)[1].offset, 0xF000 + h.size() + 10);
}

TEST(contentIds) {
    auto id = SF::contentIdFromName("0123456789ABCDEF0123456789abcdef.cnmt.nca");
    TRUE(id.has_value());
    EQ((*id)[0], 0x01);
    EQ(SF::contentIdHex(*id), std::string("0123456789abcdef0123456789abcdef"));
    TRUE(SF::contentIdFromName("0123456789abcdef0123456789abcdef.ncz").has_value());
    TRUE(!SF::contentIdFromName("0123456789abcdef0123456789abcdeg.nca").has_value());
    TRUE(!SF::contentIdFromName("game.nca").has_value());
    EQ(SF::kindOf("Game [0100].NSZ") == SF::ContainerKind::Pfs0, true);
    EQ(SF::kindOf("game.xcz") == SF::ContainerKind::Xci, true);
    FALSE(SF::isInstallable("game.zip"));
}

std::vector<uint8_t> packagedCnmt(uint8_t type, const std::vector<uint8_t>& ext, const std::vector<SF::Content>& contents,
                                  const std::vector<uint8_t>& extendedData) {
    std::vector<uint8_t> v;
    le(v, 0x0100000000010800ull, 8);
    le(v, 0x10000, 4);
    v.push_back(type);
    v.push_back(0);
    le(v, ext.size(), 2);
    le(v, contents.size(), 2);
    le(v, 0, 2);
    v.push_back(0);
    v.resize(0x20, 0);
    v.insert(v.end(), ext.begin(), ext.end());
    for (const auto& c : contents) {
        v.resize(v.size() + 0x20, 0xAA);  // hash
        auto b = SF::contentInfoBytes(c);
        v.insert(v.end(), b.begin(), b.end());
    }
    v.insert(v.end(), extendedData.begin(), extendedData.end());
    v.resize(v.size() + 0x20, 0);  // digest
    return v;
}

TEST(cnmtParsingAndInstallRecord) {
    std::vector<uint8_t> ext;
    le(ext, 0x0100000000010000ull, 8);  // application id
    le(ext, 0, 4);                      // required system version
    le(ext, 3, 4);                      // extended data size
    le(ext, 0, 8);
    SF::Content program;
    program.id.fill(0x11);
    program.size = 0x123456789Aull;
    program.type = 1;
    SF::Content delta;
    delta.id.fill(0x22);
    delta.size = 5;
    delta.type = 6;
    auto bytes = packagedCnmt(0x81, ext, {program, delta}, {7, 8, 9});
    auto cnmt = SF::parseCnmt(bytes);
    TRUE(cnmt.has_value());
    EQ(cnmt->type, 0x81);
    EQ(cnmt->version, 0x10000u);
    EQ(cnmt->applicationId(), 0x0100000000010000ull);
    EQ(cnmt->contents.size(), 2u);
    EQ(cnmt->contents[0].size, 0x123456789Aull);
    EQ(cnmt->installable().size(), 1u);
    EQ(cnmt->extendedData.size(), 3u);

    SF::Content meta;
    meta.id.fill(0x33);
    meta.size = 0x1000;
    auto rec = SF::installContentMeta(*cnmt, meta);
    // header 8 + ext 0x18 + 2 infos * 0x18 + extended data 3
    EQ(rec.size(), 8u + 0x18 + 2 * 0x18 + 3);
    EQ(rec[2], 2);              // content count includes the meta NCA
    EQ(rec[8 + 0x18], 0x33);    // meta NCA first
    EQ(rec[8 + 0x18 + 0x16], 0);  // ... typed Meta
    EQ(rec[8 + 0x18 + 0x18], 0x11);
    EQ(rec.back(), 9);
    TRUE(!SF::parseCnmt({1, 2, 3}).has_value());
}

TEST(ctrCounter) {
    std::array<uint8_t, 16> base{};
    base.fill(0xEE);
    auto ctr = SF::ctrForOffset(base, 0x12340);
    EQ(ctr[0], 0xEE);
    EQ(ctr[7], 0xEE);
    EQ(ctr[8], 0);
    EQ(ctr[14], 0x12);
    EQ(ctr[15], 0x34);
}

// An NCZ for `nca` with one CTR section covering [0x4000, end). `blockExp` 0 = solid.
std::vector<uint8_t> makeNcz(const std::vector<uint8_t>& nca, uint8_t blockExp) {
    std::vector<uint8_t> v(nca.begin(), nca.begin() + 0x4000);
    const char* magic = "NCZSECTN";
    v.insert(v.end(), magic, magic + 8);
    le(v, 1, 8);
    le(v, 0x4000, 8);
    le(v, nca.size() - 0x4000, 8);
    le(v, 3, 8);
    le(v, 0, 8);
    v.resize(v.size() + 32, 0x5A);  // key + counter
    const uint8_t* body = nca.data() + 0x4000;
    size_t bodyLen = nca.size() - 0x4000;
    if (blockExp == 0) {
        std::vector<uint8_t> z(ZSTD_compressBound(bodyLen));
        z.resize(ZSTD_compress(z.data(), z.size(), body, bodyLen, 3));
        v.insert(v.end(), z.begin(), z.end());
        return v;
    }
    size_t block = size_t(1) << blockExp;
    size_t count = (bodyLen + block - 1) / block;
    const char* bm = "NCZBLOCK";
    v.insert(v.end(), bm, bm + 8);
    v.push_back(2);
    v.push_back(1);
    v.push_back(0);
    v.push_back(blockExp);
    le(v, count, 4);
    le(v, bodyLen, 8);
    std::vector<std::vector<uint8_t>> blocks;
    for (size_t i = 0; i < count; ++i) {
        size_t n = std::min(block, bodyLen - i * block);
        std::vector<uint8_t> z(ZSTD_compressBound(n));
        z.resize(ZSTD_compress(z.data(), z.size(), body + i * block, n, 3));
        if (z.size() >= n) z.assign(body + i * block, body + i * block + n);  // stored as is
        blocks.push_back(z);
        le(v, z.size(), 4);
    }
    for (auto& b : blocks) v.insert(v.end(), b.begin(), b.end());
    return v;
}

void checkNcz(uint8_t blockExp, size_t chunk) {
    std::vector<uint8_t> nca(0x4000 + 70000);
    for (size_t i = 0; i < nca.size(); ++i) nca[i] = static_cast<uint8_t>(i < 0x4000 ? 0x77 : (i / 7) * 13);
    // Make one block incompressible, so the "stored as is" path runs too.
    for (size_t i = 0x4000; i < 0x4000 + 16384; ++i) nca[i] = static_cast<uint8_t>(i * 2654435761u >> 13);
    auto ncz = makeNcz(nca, blockExp);
    std::vector<uint8_t> out;
    size_t encrypted = 0;
    bool ordered = true;
    SF::NczDecoder dec(
        [&](const uint8_t* d, size_t n, uint64_t off) {
            ordered = ordered && off == out.size();
            out.insert(out.end(), d, d + n);
        },
        [&](uint8_t*, size_t n, uint64_t off, const SF::NczSection& s) {
            ordered = ordered && off >= s.offset && off + n <= s.offset + s.size;
            encrypted += n;
        });
    for (size_t i = 0; i < ncz.size(); i += chunk) dec.feed(ncz.data() + i, std::min(chunk, ncz.size() - i));
    dec.finish();
    TRUE(out == nca);
    TRUE(ordered);
    EQ(encrypted, nca.size() - 0x4000);
    EQ(dec.written(), nca.size());
}

TEST(nczSolidRoundTrip) {
    checkNcz(0, 1);       // byte by byte
    checkNcz(0, 65536);   // big chunks
}

TEST(nczBlockRoundTrip) {
    checkNcz(14, 3);
    checkNcz(14, 100000);
}

TEST(nczRejectsGarbage) {
    std::vector<uint8_t> junk(0x4000 + 16, 0);
    SF::NczDecoder dec([](const uint8_t*, size_t, uint64_t) {}, nullptr);
    bool threw = false;
    try {
        dec.feed(junk.data(), junk.size());
    } catch (const std::exception&) {
        threw = true;
    }
    TRUE(threw);
}

// Install plan

TEST(installPlanOrdersBaseUpdateDlc) {
    Rom rom;
    rom.files = {{4, "Game [DLC 1].nsp", 1, "dlc"},
                 {3, "Game [v65536].nsz", 1, "update"},
                 {2, "readme.txt", 1, ""},
                 {1, "Game.xci", 1, "game"}};
    auto files = InstallPlan::filesToInstall(rom);
    EQ(files.size(), 3u);
    EQ(files[0].id, 1);
    EQ(files[1].id, 3);
    EQ(files[2].id, 4);
    EQ(InstallPlan::summary(files), std::string("Base game + 1 update + 1 DLC"));
    rom.files = {{9, "a.nsp", 1, ""}, {8, "b.nsp", 1, ""}};
    EQ(InstallPlan::summary(InstallPlan::filesToInstall(rom)), std::string("2 files"));
}

TEST(installPlanFallsBackToTheRomItself) {
    Rom rom;
    rom.fsName = "Game.nsp";
    rom.fsSizeBytes = 42;
    auto files = InstallPlan::filesToInstall(rom);
    EQ(files.size(), 1u);
    EQ(files[0].id, 0);
    EQ(files[0].sizeBytes, 42);
    rom.fsName = "Game.sfc";
    EQ(InstallPlan::filesToInstall(rom).size(), 0u);
}

TEST(switchSystemAndModelFields) {
    TRUE(Cores::isSwitchSystem("switch"));
    TRUE(Cores::isSwitchSystem("", "Nintendo-Switch"));
    FALSE(Cores::isSwitchSystem("snes", "snes"));
    Rom r = Models::rom(Json::parse(R"({"id":1,"fs_name":"g.nsp","title_id":"0100000000010000",
        "files":[{"id":5,"file_name":"g.nsp","file_size_bytes":9,"category":"game"}]})"));
    EQ(r.titleId, std::string("0100000000010000"));
    EQ(r.files[0].category, std::string("game"));
}

// WebSocket framing

TEST(websocketHandshake) {
    auto req = WebSocket::handshakeRequest("h.example:8443", "/streaming/stream/api/websockets?token=a%20b", "S2V5",
                                           "https://h.example:8443", "RommSwitch");
    TRUE(req.rfind("GET /streaming/stream/api/websockets?token=a%20b HTTP/1.1\r\n", 0) == 0);
    TRUE(req.find("Host: h.example:8443\r\n") != std::string::npos);
    TRUE(req.find("Sec-WebSocket-Key: S2V5\r\n") != std::string::npos);
    TRUE(req.size() > 4 && req.substr(req.size() - 4) == "\r\n\r\n");
    TRUE(WebSocket::handshakeAccepted("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket"));
    FALSE(WebSocket::handshakeAccepted("HTTP/1.1 401 Unauthorized"));
    EQ(WebSocket::statusCode("HTTP/1.1 403 Forbidden"), 403);
    EQ(WebSocket::statusCode("garbage"), 0);
    EQ(WebSocket::base64(reinterpret_cast<const uint8_t*>("Switch"), 6), std::string("U3dpdGNo"));
    EQ(WebSocket::base64(reinterpret_cast<const uint8_t*>("ab"), 2), std::string("YWI="));
}

TEST(websocketEncodeIsMaskedAndSized) {
    std::array<uint8_t, 4> mask = {1, 2, 3, 4};
    std::string text = "START_VIDEO";
    auto f = WebSocket::encode(WebSocket::Text, reinterpret_cast<const uint8_t*>(text.data()), text.size(), mask);
    EQ(f[0], 0x81);
    EQ(f[1], 0x80 | 11);
    EQ(f[6], 'S' ^ 1);
    std::vector<uint8_t> big(70000, 7);
    auto g = WebSocket::encode(WebSocket::Binary, big.data(), big.size(), mask);
    EQ(g[1], 0x80 | 127);
    EQ(g.size(), 2u + 8 + 4 + 70000);
    std::vector<uint8_t> mid(300, 7);
    EQ(WebSocket::encode(WebSocket::Binary, mid.data(), mid.size(), mask)[1], 0x80 | 126);
}

std::vector<uint8_t> serverFrame(uint8_t first, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> f = {first};
    if (payload.size() < 126) {
        f.push_back(static_cast<uint8_t>(payload.size()));
    } else if (payload.size() <= 0xFFFF) {
        f.push_back(126);
        f.push_back(static_cast<uint8_t>(payload.size() >> 8));
        f.push_back(static_cast<uint8_t>(payload.size()));
    } else {
        f.push_back(127);
        for (int i = 7; i >= 0; --i) f.push_back(static_cast<uint8_t>(static_cast<uint64_t>(payload.size()) >> (8 * i)));
    }
    f.insert(f.end(), payload.begin(), payload.end());
    return f;
}

TEST(websocketParserReassemblesAcrossChunks) {
    std::vector<uint8_t> stream;
    auto add = [&](const std::vector<uint8_t>& f) { stream.insert(stream.end(), f.begin(), f.end()); };
    add(serverFrame(0x81, {'M', 'O', 'D', 'E'}));
    std::vector<uint8_t> video(70000, 0x04);
    add(serverFrame(0x82, video));
    add(serverFrame(0x02, {1, 2}));       // fragmented binary, first part
    add(serverFrame(0x89, {'p'}));        // ping between fragments
    add(serverFrame(0x80, {3}));          // final continuation
    WebSocket::Parser p;
    std::vector<WebSocket::Message> got;
    for (size_t i = 0; i < stream.size(); i += 1000) {
        p.feed(stream.data() + i, std::min<size_t>(1000, stream.size() - i));
        while (auto m = p.next()) got.push_back(*m);
    }
    EQ(got.size(), 4u);
    EQ(got[0].opcode, WebSocket::Text);
    EQ(std::string(got[0].payload.begin(), got[0].payload.end()), std::string("MODE"));
    EQ(got[1].payload.size(), 70000u);
    EQ(got[2].opcode, WebSocket::Ping);
    EQ(got[3].opcode, WebSocket::Binary);
    TRUE(got[3].payload == std::vector<uint8_t>({1, 2, 3}));
    WebSocket::Parser bad;
    bool threw = false;
    try {
        auto f = serverFrame(0x80, {1});  // continuation with nothing to continue
        bad.feed(f.data(), f.size());
    } catch (const std::exception&) {
        threw = true;
    }
    TRUE(threw);
}

// Selkies protocol

TEST(selkiesRoomUrls) {
    auto room = Selkies::parseRoom("https://games.example.net/streaming/?token=ab%2Bc&x=1");
    TRUE(room.has_value());
    EQ(room->origin, std::string("https://games.example.net"));
    EQ(room->basePath, std::string("/streaming/"));
    EQ(room->token, std::string("ab+c"));
    EQ(room->socketUrl(), std::string("wss://games.example.net/streaming/stream/api/websockets?token=ab%2Bc"));
    EQ(room->menuUrl(), std::string("https://games.example.net/streaming/api/session/menu?token=ab%2Bc"));
    auto plain = Selkies::parseRoom("http://10.0.0.5:8080/streaming/index.html?token=T");
    EQ(plain->socketUrl(), std::string("ws://10.0.0.5:8080/streaming/stream/api/websockets?token=T"));
    TRUE(!Selkies::parseRoom("https://h/streaming/").has_value());
}

TEST(selkiesSettingsAndInput) {
    std::string s = Selkies::settingsMessage(1280, 720, 60);
    TRUE(s.rfind("SETTINGS,", 0) == 0);
    Json j = Json::parse(s.substr(9));
    EQ(j["encoder"].get<std::string>(), std::string("h264enc"));
    EQ(j["manual_width"].get<int>(), 1280);
    EQ(j["manual_resolution"].get<bool>(), true);
    EQ(j["audioRedundancy"].get<bool>(), false);
    EQ(Selkies::padConnect(0, "Switch"), std::string("js,c,0,U3dpdGNo,4,17"));
    EQ(Selkies::padButton(0, 1, 1.f), std::string("js,b,0,1,1"));
    EQ(Selkies::padAxis(0, 3, -0.25f), std::string("js,a,0,3,-0.25"));
    EQ(Selkies::padHeartbeat(0), std::string("js,h,0"));
    EQ(Selkies::keyDown(Selkies::XK_Escape), std::string("kd,65307"));
    EQ(Selkies::keyUp(Selkies::XK_F9), std::string("ku,65478"));
    EQ(Selkies::frameAck(513, 12), std::string("CLIENT_FRAME_ACK 513 12"));
    EQ(Selkies::emulatorMenu("retroarch") == Selkies::MenuWay::BrokerToggle, true);
    EQ(Selkies::emulatorMenu("pcsx2") == Selkies::MenuWay::Escape, true);
    EQ(Selkies::emulatorMenu("eden") == Selkies::MenuWay::None, true);
    TRUE(Selkies::hasDirectCheats("duckstation"));
}

TEST(selkiesAuthSlot) {
    auto a = Selkies::parseAuthSuccess(R"(AUTH_SUCCESS,{"role": "controller", "slot": 1})");
    TRUE(a.has_value());
    EQ(a->role, std::string("controller"));
    EQ(a->padIndex(), 0);
    EQ(Selkies::parseAuthSuccess(R"(AUTH_SUCCESS,{"role":"viewer","slot":null})")->padIndex(), -1);
    EQ(Selkies::parseAuthSuccess(R"(AUTH_SUCCESS,{"role":"controller","slot":[2,3]})")->padIndex(), 1);
    TRUE(!Selkies::parseAuthSuccess("MK_ACCESS,1").has_value());
}

TEST(selkiesBinaryMessages) {
    std::vector<uint8_t> v = {0x04, 0x11, 0x02, 0x01, 0, 0, 0x05, 0x00, 0x02, 0xD0, 0, 0, 0, 0, 0, 1, 0x67};
    auto f = Selkies::parseVideo(v.data(), v.size());
    TRUE(f.has_value());
    EQ(f->codec, 1);
    TRUE(f->key);
    EQ(f->frameId, 0x0201);
    EQ(f->width, 1280);
    EQ(f->height, 720);
    EQ(f->len, 5u);
    v[1] = 0x50;  // H.265 delta
    EQ(Selkies::parseVideo(v.data(), v.size())->codec, 5);
    FALSE(Selkies::parseVideo(v.data(), v.size())->key);
    std::vector<uint8_t> a = {0x01, 0x00, 0xAA, 0xBB};
    auto pkt = Selkies::parseAudio(a.data(), a.size());
    EQ(pkt->len, 2u);
    EQ(pkt->data[0], 0xAA);
    std::vector<uint8_t> q = {0x01, 0x80};
    TRUE(Selkies::parseAudio(q.data(), q.size())->quiet);
    // One redundant block of 2 bytes, then the primary.
    std::vector<uint8_t> red = {0x01, 0x01, 0, 0, 0, 0, 0x00, 0x00, 0x00, 0x02, 0x00, 0x11, 0x22, 0x33, 0x44};
    auto r = Selkies::parseAudio(red.data(), red.size());
    EQ(r->len, 2u);
    EQ(r->data[0], 0x33);
    EQ(Selkies::kindOf(q.data(), 1) == Selkies::Kind::Audio, true);
}

// Stream session (against a fake RomM)

struct FakeBackend : StreamingBackend {
    std::deque<ClaimResult> claims;
    std::deque<SessionStatus> statuses;
    int heartbeats = 0;
    bool heartbeatEnds = false;
    int saveCalls = 0;
    bool saveReleases = true;
    std::vector<std::string> releases;

    ClaimResult claim(int, int) override {
        if (claims.empty()) {
            ClaimResult r;
            r.kind = ClaimResult::Kind::Started;
            r.session = {"psx", "c1", "DuckStation", "Game", "t0"};
            return r;
        }
        auto r = claims.front();
        claims.pop_front();
        return r;
    }
    SessionStatus status(const LaunchingSession&) override {
        if (statuses.empty()) return SessionStatus{"active", "", "/streaming/?token=T", "", ""};
        auto s = statuses.front();
        statuses.pop_front();
        return s;
    }
    SessionStatus heartbeat(const LaunchingSession&) override {
        ++heartbeats;
        return heartbeatEnds ? SessionStatus{"ended", "", "", "admin", ""} : SessionStatus{"active", "", "", "", ""};
    }
    SaveAndExitResponse saveAndExit(const LaunchingSession&) override {
        ++saveCalls;
        return {"ok", true, saveReleases};
    }
    void release(const std::string& platform, const LaunchingSession* s, bool save) override {
        releases.push_back(platform + (s ? ":held" : ":own") + (save ? ":save" : ":nosave"));
    }
};

StreamTimings fast() {
    StreamTimings t;
    t.launchPollMs = 2;
    t.launchTimeoutMs = 200;
    t.heartbeatMs = 5;
    t.releaseRetryMs = 1;
    t.claimRetryMs = 1;
    return t;
}

template <class F>
bool waitFor(F&& done) {
    for (int i = 0; i < 2000 && !done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return done();
}

TEST(streamSessionPlaysThenSavesAndQuits) {
    FakeBackend b;
    b.statuses.push_back({"active", "extracting", "", "", ""});
    StreamSession s(b, "https://h.example", fast());
    std::thread t([&] { s.run(7, 0, false, "psx"); });
    TRUE(waitFor([&] { return s.state().phase == StreamState::Phase::Playing; }));
    EQ(s.state().url, std::string("https://h.example/streaming/?token=T"));
    TRUE(waitFor([&] { return b.heartbeats >= 2; }));
    s.requestStop(true);
    t.join();
    EQ(s.state().phase == StreamState::Phase::Ended, true);
    EQ(s.state().saved, 1);
    EQ(b.saveCalls, 1);
    EQ(b.releases.size(), 0u);
}

TEST(streamSessionQuitWithoutSavingReleases) {
    FakeBackend b;
    StreamSession s(b, "https://h", fast());
    std::thread t([&] { s.run(7, 0, false, "psx"); });
    TRUE(waitFor([&] { return s.state().phase == StreamState::Phase::Playing; }));
    s.requestStop(false);
    t.join();
    EQ(b.saveCalls, 0);
    EQ(b.releases.size(), 1u);
    EQ(b.releases[0], std::string("psx:held:nosave"));
}

TEST(streamSessionSaveFallsBackToRelease) {
    FakeBackend b;
    b.saveReleases = false;  // the server never lets go
    StreamSession s(b, "https://h", fast());
    std::thread t([&] { s.run(7, 0, false, "psx"); });
    TRUE(waitFor([&] { return s.state().phase == StreamState::Phase::Playing; }));
    s.requestStop(true);
    t.join();
    EQ(b.saveCalls, 3);
    EQ(b.releases.size(), 1u);
    EQ(b.releases[0], std::string("psx:held:save"));
}

TEST(streamSessionBusyAndOwnSession) {
    FakeBackend b;
    ClaimResult busy;
    busy.kind = ClaimResult::Kind::Busy;
    busy.busy.message = "You already have a session on this platform";
    busy.ownSession = true;
    b.claims.push_back(busy);
    StreamSession s(b, "https://h", fast());
    s.run(7, 0, false, "psx");
    EQ(s.state().phase == StreamState::Phase::Busy, true);
    TRUE(s.state().ownSession);
    // "End it and play": release the own session, then claim while it drains.
    FakeBackend b2;
    b2.claims.push_back(busy);
    StreamSession s2(b2, "https://h", fast());
    std::thread t([&] { s2.run(7, 0, true, "psx"); });
    TRUE(waitFor([&] { return s2.state().phase == StreamState::Phase::Playing; }));
    s2.requestStop(false);
    t.join();
    EQ(b2.releases[0], std::string("psx:own:save"));
}

TEST(streamSessionFailuresAndServerEnd) {
    FakeBackend b;
    b.statuses.push_back({"failed", "", "", "", "missing BIOS"});
    StreamSession s(b, "https://h", fast());
    s.run(7, 0, false, "psx");
    EQ(s.state().phase == StreamState::Phase::Failed, true);
    EQ(s.state().message, std::string("missing BIOS"));

    FakeBackend f;
    ClaimResult denied;
    denied.kind = ClaimResult::Kind::Failed;
    denied.error = ApiError::http(403, "");
    f.claims.push_back(denied);
    StreamSession s2(f, "https://h", fast());
    s2.run(7, 0, false, "psx");
    TRUE(s2.state().message.find("streaming permission") != std::string::npos);

    FakeBackend e;
    e.heartbeatEnds = true;
    StreamSession s3(e, "https://h", fast());
    s3.run(7, 0, false, "psx");
    EQ(s3.state().phase == StreamState::Phase::Ended, true);
    EQ(s3.state().message, std::string("The session was ended by admin."));
}

TEST(streamingModels) {
    auto c = Models::streamingConfig(Json::parse(R"({"enabled":true,"containers":[{"platform":"psx","host":"x","label":"DuckStation","emulator":"duckstation"}]})"));
    TRUE(c.available());
    EQ(c.containerFor("psx")->emulator, std::string("duckstation"));
    TRUE(c.containerFor("n64") == nullptr);
    auto busy = Models::containerBusy(R"({"detail":{"message":"Busy now","draining":true,"rom_name":"Crash"}})");
    TRUE(busy.draining);
    EQ(busy.romName, std::string("Crash"));
    EQ(Models::containerBusy(R"({"detail":"plain"})").message, std::string("plain"));
    auto st = Models::sessionStatus(Json::parse(R"({"status":"ended","platform":"psx","termination":{"ended_by":"admin"}})"));
    FALSE(st.active());
    EQ(st.endedBy, std::string("admin"));
    auto rom = Models::rom(Json::parse(R"({"id":1,"user_states":[{"id":4,"updated_at":"2026-11-02T10:00:00","emulator":"duckstation"}]})"));
    EQ(rom.userStates.size(), 1u);
    EQ(Models::nativeStates(Json::parse(R"({"native":[4,5],"pickable":[]})")).size(), 2u);
}

// Storage (POSIX, runs in a temp folder)

TEST(storageRoundTrip) {
    std::string root = "/tmp/rommswitch-test-" + std::to_string(::getpid());
    TRUE(Storage::makeDirs(root + "/a/b"));
    TRUE(Storage::writeTextAtomic(root + "/a/b/f.json", "{\"x\":1}"));
    TRUE(Storage::writeTextAtomic(root + "/a/b/f.json", "{\"x\":2}"));
    EQ(opt(Storage::readText(root + "/a/b/f.json")), "{\"x\":2}");
    EQ(Storage::sizeOf(root), 7);
    EQ(Storage::parentOf("sdmc:/switch"), std::string("sdmc:/"));
    TRUE(Storage::removeTree(root));
    FALSE(Storage::exists(root));
}

}  // namespace

int main() {
    for (auto& [name, fn] : tests()) {
        int before = g_failures;
        fn();
        std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", name.c_str());
    }
    std::printf("\n%zu tests, %d checks, %d failed\n", tests().size(), g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
