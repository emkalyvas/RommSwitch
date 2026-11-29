#include "core/Selkies.hpp"

#include <cstdio>

#include "core/Models.hpp"
#include "core/ServerUrl.hpp"
#include "core/WebSocket.hpp"

namespace Selkies {

namespace {

uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }

std::string percentDecode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int hi = hex(s[i + 1]), lo = hex(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out += static_cast<char>(hi << 4 | lo);
                i += 2;
                continue;
            }
        }
        out += s[i] == '+' ? ' ' : s[i];
    }
    return out;
}

std::string number(float v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.4g", static_cast<double>(v));
    return buf;
}

}  // namespace

std::optional<Room> parseRoom(const std::string& roomUrl) {
    std::string origin = ServerUrl::origin(roomUrl);
    if (origin.empty()) return std::nullopt;
    std::string rest = roomUrl.substr(origin.size());
    auto hash = rest.find('#');
    if (hash != std::string::npos) rest = rest.substr(0, hash);
    auto q = rest.find('?');
    std::string path = q == std::string::npos ? rest : rest.substr(0, q);
    std::string query = q == std::string::npos ? "" : rest.substr(q + 1);
    if (path.empty()) path = "/";
    Room room;
    room.origin = origin;
    // The room page's directory: "/streaming/" for "/streaming/" or "/streaming/index.html".
    room.basePath = path.substr(0, path.find_last_of('/') + 1);
    size_t start = 0;
    while (start <= query.size()) {
        size_t amp = query.find('&', start);
        std::string pair = query.substr(start, amp == std::string::npos ? std::string::npos : amp - start);
        if (pair.rfind("token=", 0) == 0) room.token = percentDecode(pair.substr(6));
        if (amp == std::string::npos) break;
        start = amp + 1;
    }
    if (room.token.empty()) return std::nullopt;
    return room;
}

std::string Room::socketUrl() const {
    std::string ws = origin.rfind("https://", 0) == 0 ? "wss://" + origin.substr(8) : "ws://" + origin.substr(7);
    return ws + basePath + "stream/api/websockets?token=" + ServerUrl::encodeComponent(token);
}

std::string Room::menuUrl() const { return origin + basePath + "api/session/menu?token=" + ServerUrl::encodeComponent(token); }

std::string settingsMessage(int width, int height, int fps) {
    Json s = {
        {"encoder", "h264enc"},
        {"manual_resolution", true},
        {"manual_width", width},
        {"manual_height", height},
        {"initialClientWidth", width},
        {"initialClientHeight", height},
        {"framerate", fps},
        {"video_fullcolor", false},
        {"video_10bit", false},
        {"scaling_dpi", 96},
        {"displayScale", 1},
        {"useCssScaling", false},
        {"displayId", "primary"},
        // One Opus packet per message: no RED redundancy blocks to unpack.
        {"audioRedundancy", false},
    };
    return "SETTINGS," + s.dump();
}

Kind kindOf(const uint8_t* data, size_t len) {
    if (len < 1) return Kind::Other;
    switch (data[0]) {
        case 0x01: return Kind::Audio;
        case 0x03: return Kind::JpegStripe;
        case 0x04: return Kind::Video;
        case 0x07: return Kind::Padding;
        default: return Kind::Other;
    }
}

std::optional<VideoFrame> parseVideo(const uint8_t* data, size_t len) {
    if (len < 12 || data[0] != 0x04) return std::nullopt;
    VideoFrame f;
    uint8_t type = data[1];
    f.codec = type >> 4;
    if (f.codec == 0) f.codec = 1;  // an id no codec has reads as H.264
    f.key = (type & 0x0F) == 0x01;
    f.frameId = be16(data + 2);
    f.width = be16(data + 6);
    f.height = be16(data + 8);
    f.data = data + 12;
    f.len = len - 12;
    return f;
}

std::optional<AudioPacket> parseAudio(const uint8_t* data, size_t len) {
    if (len < 2 || data[0] != 0x01) return std::nullopt;
    AudioPacket a;
    a.quiet = (data[1] & 0x80) != 0;
    int nRed = data[1] & 0x7F;
    if (nRed == 0) {
        a.data = data + 2;
        a.len = len - 2;
        return a;
    }
    size_t pos = 6 + static_cast<size_t>(nRed) * 4 + 1;
    if (len < pos) return std::nullopt;
    size_t blocks = 0;
    for (int i = 0; i < nRed; ++i) {
        const uint8_t* h = data + 6 + i * 4;
        blocks += ((h[2] & 0x03) << 8) | h[3];  // low 10 bits: length
    }
    if (pos + blocks > len) return std::nullopt;
    a.data = data + pos + blocks;
    a.len = len - pos - blocks;
    return a;
}

std::optional<Auth> parseAuthSuccess(const std::string& text) {
    if (text.rfind("AUTH_SUCCESS,", 0) != 0) return std::nullopt;
    Json j = Json::parse(text.substr(13), nullptr, false);
    if (!j.is_object()) return std::nullopt;
    Auth a;
    if (j.contains("role") && j["role"].is_string()) a.role = j["role"].get<std::string>();
    if (j.contains("slot")) {
        const Json& s = j["slot"];
        if (s.is_number_integer() && s.get<int>() > 0) a.slots.push_back(s.get<int>());
        if (s.is_array()) {
            for (const auto& v : s) {
                if (v.is_number_integer() && v.get<int>() > 0) a.slots.push_back(v.get<int>());
            }
        }
    }
    return a;
}

std::string frameAck(uint16_t frameId, int heldMs) {
    return "CLIENT_FRAME_ACK " + std::to_string(frameId) + " " + std::to_string(heldMs < 0 ? 0 : heldMs);
}

std::string keyDown(uint32_t keysym) { return "kd," + std::to_string(keysym); }
std::string keyUp(uint32_t keysym) { return "ku," + std::to_string(keysym); }

std::string padConnect(int slot, const std::string& name) {
    auto b64 = WebSocket::base64(reinterpret_cast<const uint8_t*>(name.data()), name.size());
    return "js,c," + std::to_string(slot) + "," + b64 + "," + std::to_string(PAD_AXES) + "," + std::to_string(PAD_BUTTONS);
}
std::string padDisconnect(int slot) { return "js,d," + std::to_string(slot); }
std::string padButton(int slot, int button, float value) {
    return "js,b," + std::to_string(slot) + "," + std::to_string(button) + "," + number(value);
}
std::string padAxis(int slot, int axis, float value) {
    return "js,a," + std::to_string(slot) + "," + std::to_string(axis) + "," + number(value);
}
std::string padHeartbeat(int slot) { return "js,h," + std::to_string(slot); }

MenuWay emulatorMenu(const std::string& emulator) {
    if (emulator == "retroarch") return MenuWay::BrokerToggle;
    if (emulator == "duckstation" || emulator == "pcsx2" || emulator == "ppsspp") return MenuWay::Escape;
    return MenuWay::None;
}

bool hasDirectCheats(const std::string& emulator) { return emulator == "duckstation"; }

}  // namespace Selkies
