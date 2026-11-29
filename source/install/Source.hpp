#pragma once

#include <cstdint>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

// Random-access bytes of one game file: over HTTP with Range requests (no copy on the SD
// card), or from a local file when the server can't serve ranges.
class Source {
public:
    using Sink = std::function<bool(const uint8_t* data, size_t len)>;

    virtual ~Source() = default;
    virtual uint64_t size() const = 0;
    // Exactly `len` bytes at `offset`. Throws ApiException.
    virtual std::vector<uint8_t> read(uint64_t offset, size_t len) = 0;
    // Bytes [offset, offset+len) in order. Returns false when `sink` stopped it.
    virtual bool stream(uint64_t offset, uint64_t len, const Sink& sink) = 0;
};

// The server answered a Range request with the whole file.
class RangeUnsupported : public std::runtime_error {
public:
    RangeUnsupported() : std::runtime_error("The server doesn't support partial downloads.") {}
};

class HttpSource : public Source {
public:
    HttpSource(std::string url, std::vector<std::string> headers, uint64_t size);
    uint64_t size() const override { return size_; }
    std::vector<uint8_t> read(uint64_t offset, size_t len) override;
    bool stream(uint64_t offset, uint64_t len, const Sink& sink) override;

private:
    std::string url_;
    std::vector<std::string> headers_;
    uint64_t size_;
};

class FileSource : public Source {
public:
    explicit FileSource(const std::string& path);
    ~FileSource() override;
    uint64_t size() const override { return size_; }
    std::vector<uint8_t> read(uint64_t offset, size_t len) override;
    bool stream(uint64_t offset, uint64_t len, const Sink& sink) override;

private:
    FILE* file_ = nullptr;
    uint64_t size_ = 0;
};
