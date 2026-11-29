#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The client side of RFC 6455, framing only: the transport (TLS socket) lives elsewhere.
// Pure, unit-tested on the PC.
namespace WebSocket {

enum Opcode : uint8_t { Continuation = 0x0, Text = 0x1, Binary = 0x2, Close = 0x8, Ping = 0x9, Pong = 0xA };

// The HTTP Upgrade request for `pathAndQuery` on `host` ("example.com" or "example.com:8443").
std::string handshakeRequest(const std::string& host, const std::string& pathAndQuery, const std::string& key,
                             const std::string& origin, const std::string& userAgent);

// True when the response's status line is "HTTP/1.1 101".
bool handshakeAccepted(const std::string& responseHead);
// The status code of a response head (0 when unreadable).
int statusCode(const std::string& responseHead);

// One client frame: FIN set, masked with `mask` as the RFC requires of clients.
std::vector<uint8_t> encode(Opcode op, const uint8_t* data, size_t len, const std::array<uint8_t, 4>& mask);

std::string base64(const uint8_t* data, size_t len);

struct Message {
    Opcode opcode = Binary;  // Text, Binary, Close, Ping or Pong
    std::vector<uint8_t> payload;
};

// Server frames in, whole messages out (fragmented messages are reassembled; control
// frames come out as they arrive, even between fragments).
class Parser {
public:
    // Throws std::runtime_error on a protocol violation.
    void feed(const uint8_t* data, size_t len);
    std::optional<Message> next();

    static constexpr size_t MAX_MESSAGE = 64 * 1024 * 1024;

private:
    std::vector<uint8_t> buffer_;
    size_t read_ = 0;
    std::vector<uint8_t> fragments_;
    Opcode fragmentOp_ = Binary;
    bool inFragment_ = false;
    std::vector<Message> ready_;
};

}  // namespace WebSocket
