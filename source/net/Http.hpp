#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// A thin, thread-safe wrapper over libcurl. Each call uses its own easy handle, so any
// worker thread can call it. On the Switch, curl talks TLS through the console's own ssl
// service and trusts the system's CA store.
namespace Http {

struct Request {
    std::string method = "GET";
    std::string url;
    std::vector<std::string> headers;  // "Name: value"
    std::string body;
    long timeoutSec = 30;
};

struct Response {
    long code = 0;
    std::string body;
    std::string contentType;
    std::string transportError;  // set when no HTTP answer arrived

    bool transportOk() const { return transportError.empty(); }
    bool ok() const { return transportOk() && code >= 200 && code < 300; }
};

// Called with bytes so far and the total (0 when unknown). Return false to cancel.
using Progress = std::function<bool(int64_t now, int64_t total)>;

void globalInit(const std::string& userAgent);
void globalCleanup();

// Makes every transfer in flight (and any started later) give up quickly. Used at exit.
void abortAll();

Response send(const Request& request);

// Streams bytes [from, to] (inclusive) of a resource to `onData` (return false to stop).
// Needs the server to honour Range: a 200 instead of a 206 stops at once and comes back
// with `code == 200`, so the caller can fall back to a full download.
using DataSink = std::function<bool(const uint8_t* data, size_t len)>;
Response streamRange(const Request& request, uint64_t from, uint64_t to, const DataSink& onData);

// Streams the body into `path` (overwritten). A non-2xx answer leaves the error body in
// `Response::body` and removes the file.
Response download(const Request& request, const std::string& path, const Progress& progress);

}  // namespace Http
