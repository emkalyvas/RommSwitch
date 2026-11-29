#include "core/WebSocket.hpp"

#include <algorithm>
#include <stdexcept>

namespace WebSocket {

std::string handshakeRequest(const std::string& host, const std::string& pathAndQuery, const std::string& key,
                             const std::string& origin, const std::string& userAgent) {
    std::string r;
    r += "GET " + pathAndQuery + " HTTP/1.1\r\n";
    r += "Host: " + host + "\r\n";
    r += "Upgrade: websocket\r\n";
    r += "Connection: Upgrade\r\n";
    r += "Sec-WebSocket-Key: " + key + "\r\n";
    r += "Sec-WebSocket-Version: 13\r\n";
    if (!origin.empty()) r += "Origin: " + origin + "\r\n";
    if (!userAgent.empty()) r += "User-Agent: " + userAgent + "\r\n";
    r += "\r\n";
    return r;
}

int statusCode(const std::string& head) {
    // "HTTP/1.1 101 Switching Protocols"
    auto sp = head.find(' ');
    if (head.rfind("HTTP/", 0) != 0 || sp == std::string::npos || head.size() < sp + 4) return 0;
    int code = 0;
    for (size_t i = sp + 1; i < sp + 4; ++i) {
        if (head[i] < '0' || head[i] > '9') return 0;
        code = code * 10 + (head[i] - '0');
    }
    return code;
}

bool handshakeAccepted(const std::string& head) { return statusCode(head) == 101; }

std::vector<uint8_t> encode(Opcode op, const uint8_t* data, size_t len, const std::array<uint8_t, 4>& mask) {
    std::vector<uint8_t> f;
    f.reserve(len + 14);
    f.push_back(static_cast<uint8_t>(0x80 | op));
    if (len < 126) {
        f.push_back(static_cast<uint8_t>(0x80 | len));
    } else if (len <= 0xFFFF) {
        f.push_back(0x80 | 126);
        f.push_back(static_cast<uint8_t>(len >> 8));
        f.push_back(static_cast<uint8_t>(len));
    } else {
        f.push_back(0x80 | 127);
        for (int i = 7; i >= 0; --i) f.push_back(static_cast<uint8_t>(static_cast<uint64_t>(len) >> (8 * i)));
    }
    f.insert(f.end(), mask.begin(), mask.end());
    for (size_t i = 0; i < len; ++i) f.push_back(data[i] ^ mask[i & 3]);
    return f;
}

std::string base64(const uint8_t* data, size_t len) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = data[i] << 16;
        if (i + 1 < len) v |= data[i + 1] << 8;
        if (i + 2 < len) v |= data[i + 2];
        out += T[(v >> 18) & 63];
        out += T[(v >> 12) & 63];
        out += i + 1 < len ? T[(v >> 6) & 63] : '=';
        out += i + 2 < len ? T[v & 63] : '=';
    }
    return out;
}

void Parser::feed(const uint8_t* data, size_t len) {
    // Drop what earlier calls consumed before appending.
    if (read_ > 0) {
        buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<long>(read_));
        read_ = 0;
    }
    buffer_.insert(buffer_.end(), data, data + len);
    for (;;) {
        size_t avail = buffer_.size() - read_;
        if (avail < 2) return;
        const uint8_t* p = buffer_.data() + read_;
        bool fin = (p[0] & 0x80) != 0;
        if (p[0] & 0x70) throw std::runtime_error("WebSocket frame uses an extension we didn't ask for.");
        auto op = static_cast<Opcode>(p[0] & 0x0F);
        bool masked = (p[1] & 0x80) != 0;
        uint64_t plen = p[1] & 0x7F;
        size_t head = 2;
        if (plen == 126) {
            if (avail < 4) return;
            plen = (static_cast<uint64_t>(p[2]) << 8) | p[3];
            head = 4;
        } else if (plen == 127) {
            if (avail < 10) return;
            plen = 0;
            for (int i = 0; i < 8; ++i) plen = (plen << 8) | p[2 + i];
            head = 10;
        }
        if (plen > MAX_MESSAGE) throw std::runtime_error("WebSocket message too large.");
        size_t maskAt = head;
        if (masked) head += 4;
        if (avail < head + plen) return;
        std::vector<uint8_t> payload(p + head, p + head + plen);
        if (masked) {
            for (size_t i = 0; i < payload.size(); ++i) payload[i] ^= p[maskAt + (i & 3)];
        }
        read_ += head + static_cast<size_t>(plen);

        if (op == Close || op == Ping || op == Pong) {
            if (!fin || plen > 125) throw std::runtime_error("Malformed WebSocket control frame.");
            ready_.push_back({op, std::move(payload)});
            continue;
        }
        if (op == Continuation) {
            if (!inFragment_) throw std::runtime_error("Unexpected WebSocket continuation frame.");
            if (fragments_.size() + payload.size() > MAX_MESSAGE) throw std::runtime_error("WebSocket message too large.");
            fragments_.insert(fragments_.end(), payload.begin(), payload.end());
            if (fin) {
                ready_.push_back({fragmentOp_, std::move(fragments_)});
                fragments_.clear();
                inFragment_ = false;
            }
            continue;
        }
        if (op != Text && op != Binary) throw std::runtime_error("Unknown WebSocket opcode.");
        if (inFragment_) throw std::runtime_error("WebSocket message started inside another.");
        if (fin) {
            ready_.push_back({op, std::move(payload)});
        } else {
            inFragment_ = true;
            fragmentOp_ = op;
            fragments_ = std::move(payload);
        }
    }
}

std::optional<Message> Parser::next() {
    if (ready_.empty()) return std::nullopt;
    Message m = std::move(ready_.front());
    ready_.erase(ready_.begin());
    return m;
}

}  // namespace WebSocket
