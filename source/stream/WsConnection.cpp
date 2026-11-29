#include "stream/WsConnection.hpp"

#include <curl/curl.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <random>

#include "core/ApiError.hpp"
#include "core/ServerUrl.hpp"

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace {

void randomBytes(uint8_t* out, size_t n) {
#ifdef __SWITCH__
    randomGet(out, n);
#else
    static std::random_device rd;
    for (size_t i = 0; i < n; ++i) out[i] = static_cast<uint8_t>(rd());
#endif
}

uint64_t nowMs() {
#ifdef __SWITCH__
    return armTicksToNs(armGetSystemTick()) / 1000000;
#else
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}

}  // namespace

WsConnection::~WsConnection() { close(); }

void WsConnection::connect(const std::string& url, const std::string& origin, const std::string& userAgent) {
    // curl only needs an http(s) URL to know where to connect and whether to use TLS.
    std::string httpUrl;
    if (url.rfind("wss://", 0) == 0) httpUrl = "https://" + url.substr(6);
    else if (url.rfind("ws://", 0) == 0) httpUrl = "http://" + url.substr(5);
    else throw ApiException(ApiError::unexpected("Not a WebSocket address: " + url));

    std::string base = ServerUrl::origin(httpUrl);
    std::string pathAndQuery = httpUrl.substr(base.size());
    if (pathAndQuery.empty()) pathAndQuery = "/";
    std::string host = base.substr(base.find("://") + 3);

    curl_ = curl_easy_init();
    if (!curl_) throw ApiException(ApiError::unexpected("Couldn't start a connection."));
    char errbuf[CURL_ERROR_SIZE] = {0};
    curl_easy_setopt(curl_, CURLOPT_URL, (base + "/").c_str());
    curl_easy_setopt(curl_, CURLOPT_CONNECT_ONLY, 1L);
    // The Upgrade handshake is HTTP/1.1 only; without this, a curl with HTTP/2 negotiates h2
    // over ALPN and the raw handshake bytes land in an HTTP/2 session.
    curl_easy_setopt(curl_, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(curl_, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl_, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl_, CURLOPT_ERRORBUFFER, errbuf);
    CURLcode rc = curl_easy_perform(curl_);
    if (rc != CURLE_OK) throw ApiException(ApiError::network(errbuf[0] ? errbuf : curl_easy_strerror(rc)));

    uint8_t keyBytes[16];
    randomBytes(keyBytes, sizeof keyBytes);
    std::string request = WebSocket::handshakeRequest(host, pathAndQuery, WebSocket::base64(keyBytes, 16), origin, userAgent);
    if (!writeAll(reinterpret_cast<const uint8_t*>(request.data()), request.size()))
        throw ApiException(ApiError::network("The stream connection closed during setup."));

    // Read the response head; anything after it is already WebSocket data.
    std::string head;
    uint64_t deadline = nowMs() + 15000;
    char buf[4096];
    for (;;) {
        size_t n = 0;
        rc = curl_easy_recv(curl_, buf, sizeof buf, &n);
        if (rc == CURLE_AGAIN) {
            if (nowMs() > deadline) throw ApiException(ApiError::network("The stream server didn't answer."));
            usleep(2000);
            continue;
        }
        if (rc != CURLE_OK || n == 0) throw ApiException(ApiError::network("The stream connection closed during setup."));
        head.append(buf, n);
        auto end = head.find("\r\n\r\n");
        if (end == std::string::npos) {
            if (head.size() > 64 * 1024) throw ApiException(ApiError::network("The stream server sent a bad answer."));
            continue;
        }
        std::string rest = head.substr(end + 4);
        head.resize(end);
        if (!WebSocket::handshakeAccepted(head)) {
            int code = WebSocket::statusCode(head);
            if (code == 401 || code == 403)
                throw ApiException(ApiError::http(code, "The stream refused this Switch's session token."));
            throw ApiException(ApiError::http(code, "The stream server refused the connection (HTTP " + std::to_string(code) + ")."));
        }
        if (!rest.empty()) parser_.feed(reinterpret_cast<const uint8_t*>(rest.data()), rest.size());
        break;
    }
    open_ = true;
}

bool WsConnection::writeAll(const uint8_t* data, size_t len) {
    size_t sent = 0;
    int stalls = 0;
    while (sent < len) {
        size_t n = 0;
        CURLcode rc = curl_easy_send(curl_, data + sent, len - sent, &n);
        if (rc == CURLE_AGAIN) {
            if (++stalls > 5000) return false;  // ~5 s
            usleep(1000);
            continue;
        }
        if (rc != CURLE_OK) return false;
        sent += n;
        stalls = 0;
    }
    return true;
}

bool WsConnection::pump(int waitMs) {
    if (!open_) return false;
    char buf[64 * 1024];
    bool gotAny = false;
    int waited = 0;
    for (;;) {
        size_t n = 0;
        CURLcode rc = curl_easy_recv(curl_, buf, sizeof buf, &n);
        if (rc == CURLE_OK && n > 0) {
            parser_.feed(reinterpret_cast<const uint8_t*>(buf), n);
            gotAny = true;
            continue;  // drain everything that is there
        }
        if (rc == CURLE_OK && n == 0) {
            open_ = false;  // closed by the server
            return false;
        }
        if (rc != CURLE_AGAIN) {
            open_ = false;
            return false;
        }
        if (gotAny || waited >= waitMs) return true;
        usleep(1000);
        ++waited;
    }
}

bool WsConnection::sendFrame(WebSocket::Opcode op, const uint8_t* data, size_t len) {
    if (!open_) return false;
    std::array<uint8_t, 4> mask;
    randomBytes(mask.data(), mask.size());
    auto frame = WebSocket::encode(op, data, len, mask);
    if (!writeAll(frame.data(), frame.size())) {
        open_ = false;
        return false;
    }
    return true;
}

bool WsConnection::sendText(const std::string& text) {
    return sendFrame(WebSocket::Text, reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

bool WsConnection::sendPong(const std::vector<uint8_t>& payload) {
    return sendFrame(WebSocket::Pong, payload.data(), payload.size());
}

void WsConnection::close() {
    if (open_) {
        const uint8_t normal[2] = {0x03, 0xE8};  // 1000
        sendFrame(WebSocket::Close, normal, 2);
        open_ = false;
    }
    if (curl_) {
        curl_easy_cleanup(static_cast<CURL*>(curl_));
        curl_ = nullptr;
    }
}
