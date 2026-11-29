#pragma once

#include <optional>
#include <string>

#include "core/WebSocket.hpp"

typedef void CURL;

// A WebSocket client over a curl CONNECT_ONLY connection: curl does TCP and TLS (with the
// console's CA store, like every other request), the framing is core/WebSocket. Used from
// one thread only.
class WsConnection {
public:
    WsConnection() = default;
    ~WsConnection();
    WsConnection(const WsConnection&) = delete;
    WsConnection& operator=(const WsConnection&) = delete;

    // Connects and upgrades. `url` is ws:// or wss://. Throws ApiException.
    void connect(const std::string& url, const std::string& origin, const std::string& userAgent);

    // Reads whatever arrived, waiting up to `waitMs` when nothing did. False when the
    // connection is gone. Throws std::runtime_error on a protocol violation.
    bool pump(int waitMs);
    std::optional<WebSocket::Message> next() { return parser_.next(); }

    bool sendText(const std::string& text);
    bool sendPong(const std::vector<uint8_t>& payload);
    void close();

private:
    bool sendFrame(WebSocket::Opcode op, const uint8_t* data, size_t len);
    bool writeAll(const uint8_t* data, size_t len);

    CURL* curl_ = nullptr;
    WebSocket::Parser parser_;
    bool open_ = false;
};
