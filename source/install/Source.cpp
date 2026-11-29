#include "install/Source.hpp"

#include <algorithm>
#include <cstring>

#include "core/ApiError.hpp"
#include "core/Models.hpp"
#include "net/Http.hpp"

namespace {

[[noreturn]] void failHttp(const Http::Response& res) {
    if (res.code == 200) throw RangeUnsupported();
    if (!res.transportOk()) throw ApiException(ApiError::network(res.transportError));
    if (res.code == 401) throw ApiException(ApiError::unauthorized());
    throw ApiException(ApiError::http(res.code, Models::errorDetail(res.body)));
}

}  // namespace

HttpSource::HttpSource(std::string url, std::vector<std::string> headers, uint64_t size)
    : url_(std::move(url)), headers_(std::move(headers)), size_(size) {}

std::vector<uint8_t> HttpSource::read(uint64_t offset, size_t len) {
    std::vector<uint8_t> out;
    out.reserve(len);
    if (len == 0) return out;
    Http::Request req;
    req.url = url_;
    req.headers = headers_;
    Http::Response res = Http::streamRange(req, offset, offset + len - 1, [&](const uint8_t* d, size_t n) {
        out.insert(out.end(), d, d + n);
        return true;
    });
    if (res.code != 206 || !res.transportOk()) failHttp(res);
    if (out.size() != len) throw ApiException(ApiError::network("The server sent less data than asked for."));
    return out;
}

bool HttpSource::stream(uint64_t offset, uint64_t len, const Sink& sink) {
    if (len == 0) return true;
    bool stopped = false;
    uint64_t got = 0;
    Http::Request req;
    req.url = url_;
    req.headers = headers_;
    Http::Response res = Http::streamRange(req, offset, offset + len - 1, [&](const uint8_t* d, size_t n) {
        got += n;
        if (!sink(d, n)) {
            stopped = true;
            return false;
        }
        return true;
    });
    if (stopped) return false;
    if (res.code != 206 || !res.transportOk()) failHttp(res);
    if (got != len) throw ApiException(ApiError::network("The download stopped early."));
    return true;
}

FileSource::FileSource(const std::string& path) {
    file_ = std::fopen(path.c_str(), "rb");
    if (!file_) throw ApiException(ApiError::unexpected("Couldn't open " + path + "."));
    std::setvbuf(file_, nullptr, _IOFBF, 1024 * 1024);
    fseeko(file_, 0, SEEK_END);
    size_ = static_cast<uint64_t>(ftello(file_));
}

FileSource::~FileSource() {
    if (file_) std::fclose(file_);
}

std::vector<uint8_t> FileSource::read(uint64_t offset, size_t len) {
    std::vector<uint8_t> out(len);
    if (fseeko(file_, static_cast<off_t>(offset), SEEK_SET) != 0 || std::fread(out.data(), 1, len, file_) != len)
        throw ApiException(ApiError::unexpected("Couldn't read the game file from the SD card."));
    return out;
}

bool FileSource::stream(uint64_t offset, uint64_t len, const Sink& sink) {
    if (fseeko(file_, static_cast<off_t>(offset), SEEK_SET) != 0)
        throw ApiException(ApiError::unexpected("Couldn't read the game file from the SD card."));
    std::vector<uint8_t> buf(1024 * 1024);
    while (len > 0) {
        size_t want = static_cast<size_t>(std::min<uint64_t>(len, buf.size()));
        if (std::fread(buf.data(), 1, want, file_) != want)
            throw ApiException(ApiError::unexpected("Couldn't read the game file from the SD card."));
        if (!sink(buf.data(), want)) return false;
        len -= want;
    }
    return true;
}
