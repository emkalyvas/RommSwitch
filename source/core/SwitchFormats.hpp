#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// Pure parsers for Switch game containers and metadata, with no libnx dependency, so they
// are unit-tested on the PC. The layouts follow switchbrew.org (PFS0, HFS0, XCI, CNMT) and
// the nsz project (NCZ).
namespace SwitchFormats {

using ContentId = std::array<uint8_t, 16>;

// One file inside a PFS0 (NSP/NSZ) or HFS0 (XCI partitions). `offset` is absolute within
// the container file.
struct Entry {
    std::string name;
    uint64_t offset = 0;
    uint64_t size = 0;
};

enum class ContainerKind { Pfs0, Xci, Unknown };
// By file extension: .nsp/.nsz -> PFS0, .xci/.xcz -> XCI.
ContainerKind kindOf(const std::string& fileName);
bool isInstallable(const std::string& fileName);

// PFS0/HFS0 headers. `headerSize` needs the first 16 bytes and returns the full header
// size (0 when the magic is wrong); `parse` needs the full header.
uint64_t pfs0HeaderSize(const uint8_t* data, size_t len);
std::optional<std::vector<Entry>> parsePfs0(const uint8_t* data, size_t len, uint64_t baseOffset);
uint64_t hfs0HeaderSize(const uint8_t* data, size_t len);
std::optional<std::vector<Entry>> parseHfs0(const uint8_t* data, size_t len, uint64_t baseOffset);

// XCI: where the root HFS0 header starts and how long it is, from the first 0x1200 bytes.
// Handles dumps with and without the 0x1000-byte key area in front.
struct XciRoot {
    uint64_t offset = 0;
    uint64_t headerSize = 0;
};
std::optional<XciRoot> parseXciHeader(const uint8_t* data, size_t len);

// "0123456789abcdef0123456789abcdef.nca" -> content id; nullopt for other names.
std::optional<ContentId> contentIdFromName(const std::string& name);
std::string contentIdHex(const ContentId& id);
bool endsWith(const std::string& s, const std::string& suffix);

// A content listed in a packaged CNMT.
struct Content {
    ContentId id{};
    uint64_t size = 0;
    uint8_t type = 0;  // NcmContentType: 0 Meta, 1 Program, 2 Data, 3 Control, 4 HtmlDocument, 5 LegalInformation, 6 DeltaFragment
    uint8_t idOffset = 0;
};

// A packaged content meta (the .cnmt file inside the meta NCA).
struct Cnmt {
    uint64_t titleId = 0;
    uint32_t version = 0;
    uint8_t type = 0;  // NcmContentMetaType: 0x80 Application, 0x81 Patch, 0x82 AddOnContent, 0x83 Delta, 0x84 DataPatch
    uint8_t attributes = 0;
    std::vector<uint8_t> extendedHeader;
    std::vector<Content> contents;       // every listed content, delta fragments included
    std::vector<uint8_t> metaInfos;      // raw NcmContentMetaInfo records (0x10 each)
    std::vector<uint8_t> extendedData;   // patches and data patches only

    // The application this belongs to (itself for an application).
    uint64_t applicationId() const;
    // Contents to install: everything except delta fragments.
    std::vector<Content> installable() const;
    uint64_t installSize() const;
};
std::optional<Cnmt> parseCnmt(const std::vector<uint8_t>& bytes);

// The record ncm's content meta database stores: header, extended header, the meta NCA's
// content info followed by the other contents, meta infos, then extended data.
std::vector<uint8_t> installContentMeta(const Cnmt& cnmt, const Content& metaNca);

// Little-endian NcmContentInfo (0x18 bytes) for `c`.
std::array<uint8_t, 0x18> contentInfoBytes(const Content& c);

// NCZ: a compressed NCA. The first 0x4000 bytes are the NCA header as is; then come the
// sections to re-encrypt, an optional block table, and zstd data.
struct NczSection {
    uint64_t offset = 0;
    uint64_t size = 0;
    uint64_t cryptoType = 0;  // 3 = AES-CTR, 4 = BKTR (also CTR); others are stored as is
    std::array<uint8_t, 16> key{};
    std::array<uint8_t, 16> counter{};

    bool encrypted() const { return cryptoType == 3 || cryptoType == 4; }
};

// The AES-CTR counter for an NCA offset: the section counter's upper 8 bytes, then
// (offset >> 4) big-endian.
std::array<uint8_t, 16> ctrForOffset(const std::array<uint8_t, 16>& sectionCounter, uint64_t offset);

// Turns an NCZ byte stream back into the original NCA, fed in chunks of any size. The
// sink gets the NCA's bytes in order, with their absolute offset; `encrypt` is called on
// each run that falls in an encrypted section, before it reaches the sink.
class NczDecoder {
public:
    using Sink = std::function<void(const uint8_t* data, size_t len, uint64_t ncaOffset)>;
    using Encrypt = std::function<void(uint8_t* data, size_t len, uint64_t ncaOffset, const NczSection& section)>;

    NczDecoder(Sink sink, Encrypt encrypt);
    ~NczDecoder();
    NczDecoder(const NczDecoder&) = delete;
    NczDecoder& operator=(const NczDecoder&) = delete;

    // Throws std::runtime_error on malformed input.
    void feed(const uint8_t* data, size_t len);
    // Throws when the stream ended early.
    void finish();
    uint64_t written() const { return out_; }

private:
    enum class State { NcaHeader, SectionCount, Sections, BlockMagic, BlockHeader, BlockSizes, Solid, Blocks };

    void emit(uint8_t* data, size_t len);
    bool need(size_t n, const uint8_t*& data, size_t& len);
    void decompressSolid(const uint8_t* data, size_t len);
    void feedBlocks(const uint8_t* data, size_t len);

    Sink sink_;
    Encrypt encrypt_;
    State state_ = State::NcaHeader;
    std::vector<uint8_t> pending_;
    std::vector<NczSection> sections_;
    uint64_t sectionCount_ = 0;
    uint64_t out_ = 0;
    // Block mode.
    uint32_t blockExponent_ = 0;
    uint32_t blockCount_ = 0;
    uint64_t blockDecompressedTotal_ = 0;
    std::vector<uint32_t> blockSizes_;
    uint32_t blockIndex_ = 0;
    void* dstream_ = nullptr;  // ZSTD_DStream*
};

}  // namespace SwitchFormats
