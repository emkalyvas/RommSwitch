#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The Selkies 2.2.1 WebSocket protocol, as the webstation container speaks it, read from
// selkies-project/selkies at tag 2.2.1 (addons/selkies-web-core/selkies-ws-core.js and
// src/selkies/websockets_mode.py, input_handler.py). Pure, unit-tested on the PC.
namespace Selkies {

// Where a RomM stream room lives: "https://host/streaming/?token=T".
struct Room {
    std::string origin;    // "https://host"
    std::string basePath;  // "/streaming/"
    std::string token;

    // wss://host/streaming/stream/api/websockets?token=T (the room's iframe is stream/?token=T).
    std::string socketUrl() const;
    // romm-broker's RetroArch Quick Menu toggle: POST .../api/session/menu?token=T.
    std::string menuUrl() const;
};
std::optional<Room> parseRoom(const std::string& roomUrl);

// The first message after connecting: what to stream and at which size.
std::string settingsMessage(int width, int height, int fps);

// Server -> client binary messages.
enum class Kind { Audio, JpegStripe, Video, Padding, Other };
Kind kindOf(const uint8_t* data, size_t len);

struct VideoFrame {
    int codec = 1;  // 1 H.264, 2 VP8, 3 VP9, 4 AV1, 5 H.265
    bool key = false;
    uint16_t frameId = 0;
    uint16_t width = 0, height = 0;
    const uint8_t* data = nullptr;  // Annex-B access unit
    size_t len = 0;
};
// 0x04, then the frame type byte (low nibble 1 = key, high nibble codec), then big-endian
// frame id, stripe y, width, height, reference id: 12 bytes before the payload.
std::optional<VideoFrame> parseVideo(const uint8_t* data, size_t len);

struct AudioPacket {
    bool quiet = false;
    const uint8_t* data = nullptr;  // one Opus packet (48 kHz stereo); empty when quiet
    size_t len = 0;
};
// 0x01, a flag byte (0x80 quiet, low bits = redundant blocks), then Opus. With redundancy,
// a 4-byte timestamp and 4-byte block headers precede it; only the primary is returned.
std::optional<AudioPacket> parseAudio(const uint8_t* data, size_t len);

// `AUTH_SUCCESS,{"role":"controller","slot":1}`: with token auth, the server accepts
// gamepad messages only for the slot(s) the token holds, as pad index slot - 1.
struct Auth {
    std::string role;
    std::vector<int> slots;  // one-based; empty = no gamepad allowed
    // The pad index to send on (the first slot), or -1.
    int padIndex() const { return slots.empty() ? -1 : slots.front() - 1; }
};
std::optional<Auth> parseAuthSuccess(const std::string& text);

// Client -> server text messages.
std::string frameAck(uint16_t frameId, int heldMs);
std::string keyDown(uint32_t keysym);
std::string keyUp(uint32_t keysym);
constexpr uint32_t XK_Escape = 0xFF1B;
constexpr uint32_t XK_Return = 0xFF0D;
constexpr uint32_t XK_F9 = 0xFFC6;

// Gamepads use the W3C standard mapping: 17 buttons, 4 axes (-1..1, down/right positive).
constexpr int PAD_BUTTONS = 17;
constexpr int PAD_AXES = 4;
std::string padConnect(int slot, const std::string& name);
std::string padDisconnect(int slot);
std::string padButton(int slot, int button, float value);
std::string padAxis(int slot, int axis, float value);
std::string padHeartbeat(int slot);

// Standard-mapping button indices.
enum PadButton {
    South = 0, East = 1, West = 2, North = 3, LB = 4, RB = 5, LT = 6, RT = 7, Select = 8, Start = 9,
    LStick = 10, RStick = 11, DUp = 12, DDown = 13, DLeft = 14, DRight = 15, Guide = 16,
};

// How to open the running emulator's own menu: RetroArch
// through the broker's toggle, DuckStation/PCSX2/PPSSPP with Escape, others not at all
// (Escape quits some of them). DuckStation also opens its cheat list on F9.
enum class MenuWay { None, BrokerToggle, Escape };
MenuWay emulatorMenu(const std::string& emulator);
bool hasDirectCheats(const std::string& emulator);

}  // namespace Selkies
