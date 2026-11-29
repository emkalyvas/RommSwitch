#include "net/Http.hpp"

#include <curl/curl.h>

#include <cstdio>
#include <memory>

namespace {

std::atomic<bool> g_abort{false};
std::string g_userAgent = "RommSwitch";

struct Transfer {
    std::string* body = nullptr;
    FILE* file = nullptr;
    long code = 0;
    std::string errorBody;  // a failed download's body, kept out of the file
    const Http::Progress* progress = nullptr;
    const Http::DataSink* sink = nullptr;  // range streaming
    CURL* curl = nullptr;
    bool checkedCode = false;
};

size_t onWrite(char* data, size_t size, size_t count, void* user) {
    auto* t = static_cast<Transfer*>(user);
    size_t n = size * count;
    if (t->sink) {
        if (!t->checkedCode) {
            curl_easy_getinfo(t->curl, CURLINFO_RESPONSE_CODE, &t->code);
            t->checkedCode = true;
        }
        if (t->code != 206) {
            // An error body is worth keeping; a whole file sent instead of a range is not.
            if (t->code >= 300 && t->errorBody.size() < 64 * 1024) {
                t->errorBody.append(data, n);
                return n;
            }
            return 0;
        }
        return (*t->sink)(reinterpret_cast<const uint8_t*>(data), n) ? n : 0;
    }
    if (t->file) {
        if (!t->checkedCode) {
            curl_easy_getinfo(t->curl, CURLINFO_RESPONSE_CODE, &t->code);
            t->checkedCode = true;
        }
        if (t->code < 200 || t->code >= 300) {
            if (t->errorBody.size() < 64 * 1024) t->errorBody.append(data, n);
            return n;
        }
        return std::fwrite(data, 1, n, t->file);
    }
    t->body->append(data, n);
    return n;
}

int onProgress(void* user, curl_off_t dlTotal, curl_off_t dlNow, curl_off_t, curl_off_t) {
    if (g_abort.load()) return 1;
    auto* t = static_cast<Transfer*>(user);
    if (t->progress && *t->progress && !(*t->progress)(static_cast<int64_t>(dlNow), static_cast<int64_t>(dlTotal)))
        return 1;
    return 0;
}

Http::Response perform(const Http::Request& req, Transfer& t, bool isDownload) {
    Http::Response res;
    if (g_abort.load()) {
        res.transportError = "cancelled";
        return res;
    }
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) {
        res.transportError = "curl init failed";
        return res;
    }
    t.curl = curl.get();
    CURL* c = curl.get();
    char errbuf[CURL_ERROR_SIZE] = {0};

    curl_slist* headers = nullptr;
    for (const auto& h : req.headers) headers = curl_slist_append(headers, h.c_str());
    if (!req.body.empty() || req.method == "POST" || req.method == "PUT")
        headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, "Accept: application/json, */*");

    curl_easy_setopt(c, CURLOPT_URL, req.url.c_str());
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(c, CURLOPT_USERAGENT, g_userAgent.c_str());
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    // Custom headers (the bearer token) are never re-sent to another host on a redirect.
    curl_easy_setopt(c, CURLOPT_UNRESTRICTED_AUTH, 0L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, errbuf);
    // Game files are already compressed, and a gzipped range would no longer be a range.
    if (!isDownload) curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_BUFFERSIZE, isDownload ? 512L * 1024 : 64L * 1024);
    if (isDownload) {
        // Big games take long: give up only when the transfer stalls for a minute.
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 60L);
    } else {
        curl_easy_setopt(c, CURLOPT_TIMEOUT, req.timeoutSec);
    }
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onWrite);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &t);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, onProgress);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &t);

    if (req.method == "POST") {
        curl_easy_setopt(c, CURLOPT_POST, 1L);
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, req.body.c_str());
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(req.body.size()));
    } else if (req.method != "GET") {
        curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, req.method.c_str());
        if (!req.body.empty()) {
            curl_easy_setopt(c, CURLOPT_POSTFIELDS, req.body.c_str());
            curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(req.body.size()));
        }
    }

    CURLcode rc = curl_easy_perform(c);
    curl_slist_free_all(headers);

    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &res.code);
    if (rc != CURLE_OK) {
        res.transportError = errbuf[0] ? errbuf : curl_easy_strerror(rc);
        return res;
    }
    char* type = nullptr;
    curl_easy_getinfo(c, CURLINFO_CONTENT_TYPE, &type);
    if (type) res.contentType = type;
    return res;
}

}  // namespace

namespace Http {

void globalInit(const std::string& userAgent) {
    g_userAgent = userAgent;
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

void globalCleanup() { curl_global_cleanup(); }

void abortAll() { g_abort.store(true); }

Response send(const Request& request) {
    std::string body;
    Transfer t;
    t.body = &body;
    Response res = perform(request, t, false);
    res.body = std::move(body);
    return res;
}

Response streamRange(const Request& request, uint64_t from, uint64_t to, const DataSink& onData) {
    Request req = request;
    req.headers.push_back("Range: bytes=" + std::to_string(from) + "-" + std::to_string(to));
    Transfer t;
    std::string unused;
    t.body = &unused;
    t.sink = &onData;
    Response res = perform(req, t, true);
    if (res.code == 0) res.code = t.code;
    if (!t.errorBody.empty()) res.body = t.errorBody;
    // A server that ignored the range: report it as such, not as a network failure.
    if (res.code == 200) res.transportError.clear();
    return res;
}

Response download(const Request& request, const std::string& path, const Progress& progress) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        Response res;
        res.transportError = "Can't write to the SD card (" + path + ").";
        return res;
    }
    // A large stdio buffer: the SD card is much faster with big writes.
    std::setvbuf(f, nullptr, _IOFBF, 1024 * 1024);
    Transfer t;
    t.file = f;
    t.progress = &progress;
    Response res = perform(request, t, true);
    bool closed = std::fclose(f) == 0;
    if (!res.ok()) {
        if (!t.errorBody.empty()) res.body = t.errorBody;
        std::remove(path.c_str());
    } else if (!closed) {
        res.transportError = "Couldn't finish writing to the SD card. Is it full?";
        std::remove(path.c_str());
    }
    return res;
}

}  // namespace Http
