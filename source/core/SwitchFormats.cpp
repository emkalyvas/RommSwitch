#include "core/SwitchFormats.hpp"

#include <zstd.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <stdexcept>

namespace SwitchFormats {

namespace {

uint16_t u16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t u32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }
uint64_t u64(const uint8_t* p) { return u32(p) | (static_cast<uint64_t>(u32(p + 4)) << 32); }

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

uint64_t tableHeaderSize(const uint8_t* data, size_t len, const char* magic, uint64_t entrySize) {
    if (len < 16 || std::memcmp(data, magic, 4) != 0) return 0;
    uint64_t count = u32(data + 4);
    uint64_t strings = u32(data + 8);
    if (count > 100000 || strings > 64 * 1024 * 1024) return 0;
    return 16 + count * entrySize + strings;
}

std::optional<std::vector<Entry>> parseTable(const uint8_t* data, size_t len, uint64_t baseOffset, const char* magic,
                                             uint64_t entrySize) {
    uint64_t header = tableHeaderSize(data, len, magic, entrySize);
    if (header == 0 || len < header) return std::nullopt;
    uint64_t count = u32(data + 4);
    uint64_t stringsAt = 16 + count * entrySize;
    uint64_t stringsLen = u32(data + 8);
    std::vector<Entry> out;
    for (uint64_t i = 0; i < count; ++i) {
        const uint8_t* e = data + 16 + i * entrySize;
        uint64_t nameOff = u32(e + 16);
        if (nameOff >= stringsLen) return std::nullopt;
        const char* name = reinterpret_cast<const char*>(data + stringsAt + nameOff);
        size_t maxLen = stringsLen - nameOff;
        Entry entry;
        entry.name.assign(name, strnlen(name, maxLen));
        entry.offset = baseOffset + header + u64(e);
        entry.size = u64(e + 8);
        out.push_back(std::move(entry));
    }
    return out;
}

void put16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(x & 0xFF);
    v.push_back(x >> 8);
}

}  // namespace

bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && lower(s.substr(s.size() - suffix.size())) == lower(suffix);
}

ContainerKind kindOf(const std::string& fileName) {
    if (endsWith(fileName, ".nsp") || endsWith(fileName, ".nsz")) return ContainerKind::Pfs0;
    if (endsWith(fileName, ".xci") || endsWith(fileName, ".xcz")) return ContainerKind::Xci;
    return ContainerKind::Unknown;
}

bool isInstallable(const std::string& fileName) { return kindOf(fileName) != ContainerKind::Unknown; }

uint64_t pfs0HeaderSize(const uint8_t* data, size_t len) { return tableHeaderSize(data, len, "PFS0", 0x18); }

std::optional<std::vector<Entry>> parsePfs0(const uint8_t* data, size_t len, uint64_t baseOffset) {
    return parseTable(data, len, baseOffset, "PFS0", 0x18);
}

uint64_t hfs0HeaderSize(const uint8_t* data, size_t len) { return tableHeaderSize(data, len, "HFS0", 0x40); }

std::optional<std::vector<Entry>> parseHfs0(const uint8_t* data, size_t len, uint64_t baseOffset) {
    return parseTable(data, len, baseOffset, "HFS0", 0x40);
}

std::optional<XciRoot> parseXciHeader(const uint8_t* data, size_t len) {
    for (uint64_t shift : {uint64_t(0), uint64_t(0x1000)}) {
        if (len < shift + 0x140) continue;
        const uint8_t* h = data + shift + 0x100;
        if (std::memcmp(h, "HEAD", 4) != 0) continue;
        XciRoot root;
        root.offset = shift + u64(data + shift + 0x130);
        root.headerSize = u64(data + shift + 0x138);
        if (root.headerSize < 16 || root.headerSize > 64 * 1024 * 1024) return std::nullopt;
        return root;
    }
    return std::nullopt;
}

std::optional<ContentId> contentIdFromName(const std::string& name) {
    if (name.size() < 36) return std::nullopt;
    std::string ext = lower(name.substr(32));
    if (ext != ".nca" && ext != ".ncz" && ext != ".cnmt.nca" && ext != ".cnmt.ncz") return std::nullopt;
    ContentId id{};
    for (int i = 0; i < 16; ++i) {
        auto hex = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            return -1;
        };
        int hi = hex(name[2 * i]), lo = hex(name[2 * i + 1]);
        if (hi < 0 || lo < 0) return std::nullopt;
        id[i] = static_cast<uint8_t>(hi << 4 | lo);
    }
    return id;
}

std::string contentIdHex(const ContentId& id) {
    static const char* HEX = "0123456789abcdef";
    std::string s;
    for (uint8_t b : id) {
        s += HEX[b >> 4];
        s += HEX[b & 15];
    }
    return s;
}

uint64_t Cnmt::applicationId() const {
    // Patches, add-ons and data patches name their application in the extended header.
    if ((type == 0x81 || type == 0x82) && extendedHeader.size() >= 8) return u64(extendedHeader.data());
    if (type == 0x84 && extendedHeader.size() >= 16) return u64(extendedHeader.data() + 8);
    return titleId;
}

std::vector<Content> Cnmt::installable() const {
    std::vector<Content> out;
    for (const auto& c : contents) {
        if (c.type <= 5) out.push_back(c);
    }
    return out;
}

uint64_t Cnmt::installSize() const {
    uint64_t total = 0;
    for (const auto& c : installable()) total += c.size;
    return total;
}

std::optional<Cnmt> parseCnmt(const std::vector<uint8_t>& bytes) {
    const size_t HEADER = 0x20, PACKAGED_INFO = 0x38, META_INFO = 0x10;
    if (bytes.size() < HEADER) return std::nullopt;
    const uint8_t* d = bytes.data();
    Cnmt c;
    c.titleId = u64(d);
    c.version = u32(d + 8);
    c.type = d[0xC];
    uint16_t extSize = u16(d + 0xE);
    uint16_t contentCount = u16(d + 0x10);
    uint16_t metaCount = u16(d + 0x12);
    c.attributes = d[0x14];
    size_t pos = HEADER;
    if (bytes.size() < pos + extSize) return std::nullopt;
    c.extendedHeader.assign(d + pos, d + pos + extSize);
    pos += extSize;
    if (bytes.size() < pos + contentCount * PACKAGED_INFO + metaCount * META_INFO) return std::nullopt;
    for (uint16_t i = 0; i < contentCount; ++i, pos += PACKAGED_INFO) {
        const uint8_t* info = d + pos + 0x20;  // after the SHA-256 hash
        Content content;
        std::memcpy(content.id.data(), info, 16);
        content.size = u32(info + 0x10) | (static_cast<uint64_t>(u16(info + 0x14)) << 32);
        content.type = info[0x16];
        content.idOffset = info[0x17];
        c.contents.push_back(content);
    }
    c.metaInfos.assign(d + pos, d + pos + metaCount * META_INFO);
    pos += metaCount * META_INFO;
    // Patch / data patch extended data size lives in the extended header.
    uint32_t extendedDataSize = 0;
    if (c.type == 0x81 && extSize >= 0x10) extendedDataSize = u32(c.extendedHeader.data() + 0xC);
    if (c.type == 0x84 && extSize >= 0x18) extendedDataSize = u32(c.extendedHeader.data() + 0x14);
    if (extendedDataSize > 0) {
        if (bytes.size() < pos + extendedDataSize) return std::nullopt;
        c.extendedData.assign(d + pos, d + pos + extendedDataSize);
    }
    return c;
}

std::array<uint8_t, 0x18> contentInfoBytes(const Content& c) {
    std::array<uint8_t, 0x18> b{};
    std::memcpy(b.data(), c.id.data(), 16);
    for (int i = 0; i < 6; ++i) b[0x10 + i] = static_cast<uint8_t>(c.size >> (8 * i));
    b[0x16] = c.type;
    b[0x17] = c.idOffset;
    return b;
}

std::vector<uint8_t> installContentMeta(const Cnmt& cnmt, const Content& metaNca) {
    auto contents = cnmt.installable();
    std::vector<uint8_t> out;
    // NcmContentMetaHeader
    put16(out, static_cast<uint16_t>(cnmt.extendedHeader.size()));
    put16(out, static_cast<uint16_t>(contents.size() + 1));  // + the meta NCA itself
    put16(out, static_cast<uint16_t>(cnmt.metaInfos.size() / 0x10));
    out.push_back(cnmt.attributes);
    out.push_back(0);  // storage id
    out.insert(out.end(), cnmt.extendedHeader.begin(), cnmt.extendedHeader.end());
    Content meta = metaNca;
    meta.type = 0;  // Meta
    auto m = contentInfoBytes(meta);
    out.insert(out.end(), m.begin(), m.end());
    for (const auto& c : contents) {
        auto b = contentInfoBytes(c);
        out.insert(out.end(), b.begin(), b.end());
    }
    out.insert(out.end(), cnmt.metaInfos.begin(), cnmt.metaInfos.end());
    out.insert(out.end(), cnmt.extendedData.begin(), cnmt.extendedData.end());
    return out;
}

std::array<uint8_t, 16> ctrForOffset(const std::array<uint8_t, 16>& sectionCounter, uint64_t offset) {
    std::array<uint8_t, 16> ctr = sectionCounter;
    uint64_t block = offset >> 4;
    for (int i = 0; i < 8; ++i) {
        ctr[15 - i] = static_cast<uint8_t>(block & 0xFF);
        block >>= 8;
    }
    return ctr;
}

// NczDecoder

namespace {
constexpr size_t NCA_HEADER = 0x4000;
constexpr size_t SECTION_ENTRY = 0x40;
constexpr size_t BLOCK_HEADER = 0x18;
}  // namespace

NczDecoder::NczDecoder(Sink sink, Encrypt encrypt) : sink_(std::move(sink)), encrypt_(std::move(encrypt)) {}

NczDecoder::~NczDecoder() {
    if (dstream_) ZSTD_freeDStream(static_cast<ZSTD_DStream*>(dstream_));
}

void NczDecoder::emit(uint8_t* data, size_t len) {
    // Split at section boundaries and encrypt the parts inside encrypted sections.
    size_t done = 0;
    while (done < len) {
        uint64_t at = out_ + done;
        size_t run = len - done;
        const NczSection* inside = nullptr;
        for (const auto& s : sections_) {
            if (at >= s.offset && at < s.offset + s.size) {
                inside = &s;
                run = static_cast<size_t>(std::min<uint64_t>(run, s.offset + s.size - at));
                break;
            }
            if (s.offset > at) run = static_cast<size_t>(std::min<uint64_t>(run, s.offset - at));
        }
        if (inside && inside->encrypted() && encrypt_) encrypt_(data + done, run, at, *inside);
        done += run;
    }
    sink_(data, len, out_);
    out_ += len;
}

// Collects bytes into pending_ until it holds n; true when it does.
bool NczDecoder::need(size_t n, const uint8_t*& data, size_t& len) {
    size_t take = std::min(len, n - std::min(n, pending_.size()));
    pending_.insert(pending_.end(), data, data + take);
    data += take;
    len -= take;
    return pending_.size() >= n;
}

void NczDecoder::feed(const uint8_t* data, size_t len) {
    while (len > 0) {
        switch (state_) {
            case State::NcaHeader:
                if (!need(NCA_HEADER, data, len)) return;
                // The NCA header is stored as is (still encrypted with the header key).
                sink_(pending_.data(), NCA_HEADER, 0);
                out_ = NCA_HEADER;
                pending_.clear();
                state_ = State::SectionCount;
                break;
            case State::SectionCount:
                if (!need(16, data, len)) return;
                if (std::memcmp(pending_.data(), "NCZSECTN", 8) != 0) throw std::runtime_error("Not an NCZ file.");
                sectionCount_ = u64(pending_.data() + 8);
                if (sectionCount_ == 0 || sectionCount_ > 64) throw std::runtime_error("Damaged NCZ section table.");
                pending_.clear();
                state_ = State::Sections;
                break;
            case State::Sections: {
                if (!need(sectionCount_ * SECTION_ENTRY, data, len)) return;
                for (uint64_t i = 0; i < sectionCount_; ++i) {
                    const uint8_t* e = pending_.data() + i * SECTION_ENTRY;
                    NczSection s;
                    s.offset = u64(e);
                    s.size = u64(e + 8);
                    s.cryptoType = u64(e + 16);
                    std::memcpy(s.key.data(), e + 32, 16);
                    std::memcpy(s.counter.data(), e + 48, 16);
                    sections_.push_back(s);
                }
                std::sort(sections_.begin(), sections_.end(),
                          [](const NczSection& a, const NczSection& b) { return a.offset < b.offset; });
                pending_.clear();
                state_ = State::BlockMagic;
                break;
            }
            case State::BlockMagic:
                if (!need(8, data, len)) return;
                if (std::memcmp(pending_.data(), "NCZBLOCK", 8) == 0) {
                    state_ = State::BlockHeader;  // keep the magic: the header is parsed whole
                } else {
                    // Solid: one zstd stream, and these 8 bytes are already part of it.
                    dstream_ = ZSTD_createDStream();
                    ZSTD_initDStream(static_cast<ZSTD_DStream*>(dstream_));
                    std::vector<uint8_t> head;
                    head.swap(pending_);
                    state_ = State::Solid;
                    decompressSolid(head.data(), head.size());
                }
                break;
            case State::BlockHeader: {
                if (!need(BLOCK_HEADER, data, len)) return;
                const uint8_t* h = pending_.data();
                blockExponent_ = h[11];
                blockCount_ = u32(h + 12);
                blockDecompressedTotal_ = u64(h + 16);
                if (blockExponent_ < 14 || blockExponent_ > 32 || blockCount_ == 0)
                    throw std::runtime_error("Damaged NCZ block table.");
                pending_.clear();
                state_ = State::BlockSizes;
                break;
            }
            case State::BlockSizes:
                if (!need(static_cast<size_t>(blockCount_) * 4, data, len)) return;
                for (uint32_t i = 0; i < blockCount_; ++i) blockSizes_.push_back(u32(pending_.data() + 4 * i));
                pending_.clear();
                state_ = State::Blocks;
                break;
            case State::Solid:
                decompressSolid(data, len);
                return;
            case State::Blocks:
                feedBlocks(data, len);
                return;
        }
    }
}

void NczDecoder::decompressSolid(const uint8_t* data, size_t len) {
    auto* ds = static_cast<ZSTD_DStream*>(dstream_);
    std::vector<uint8_t> out(ZSTD_DStreamOutSize());
    ZSTD_inBuffer in{data, len, 0};
    while (in.pos < in.size) {
        ZSTD_outBuffer o{out.data(), out.size(), 0};
        size_t rc = ZSTD_decompressStream(ds, &o, &in);
        if (ZSTD_isError(rc)) throw std::runtime_error(std::string("NCZ decompression failed: ") + ZSTD_getErrorName(rc));
        if (o.pos > 0) emit(out.data(), o.pos);
    }
}

void NczDecoder::feedBlocks(const uint8_t* data, size_t len) {
    const uint64_t blockSize = uint64_t(1) << blockExponent_;
    while (len > 0) {
        if (blockIndex_ >= blockCount_) return;  // trailing bytes: ignore
        size_t compressed = blockSizes_[blockIndex_];
        if (!need(compressed, data, len)) return;
        uint64_t remaining = blockDecompressedTotal_ - static_cast<uint64_t>(blockIndex_) * blockSize;
        size_t expected = static_cast<size_t>(std::min(blockSize, remaining));
        std::vector<uint8_t> block(expected);
        if (compressed < expected) {
            size_t rc = ZSTD_decompress(block.data(), expected, pending_.data(), compressed);
            if (ZSTD_isError(rc) || rc != expected) throw std::runtime_error("NCZ block decompression failed.");
        } else {
            // Blocks that don't shrink are stored as is.
            std::memcpy(block.data(), pending_.data(), expected);
        }
        pending_.clear();
        ++blockIndex_;
        emit(block.data(), expected);
    }
}

void NczDecoder::finish() {
    if (state_ == State::Blocks && blockIndex_ < blockCount_) throw std::runtime_error("The NCZ file ended early.");
    if (state_ != State::Blocks && state_ != State::Solid) throw std::runtime_error("The NCZ file ended early.");
}

}  // namespace SwitchFormats
