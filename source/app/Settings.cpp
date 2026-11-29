#include "app/Settings.hpp"

#include <cstdio>
#include <random>

#include "app/Storage.hpp"
#include "core/Models.hpp"

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace {

std::string newDeviceId() {
    unsigned char bytes[16];
#ifdef __SWITCH__
    randomGet(bytes, sizeof bytes);
#else
    std::random_device rd;
    for (auto& b : bytes) b = static_cast<unsigned char>(rd());
#endif
    // A version 4 UUID.
    bytes[6] = (bytes[6] & 0x0F) | 0x40;
    bytes[8] = (bytes[8] & 0x3F) | 0x80;
    char out[37];
    std::snprintf(out, sizeof out, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", bytes[0],
                  bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6], bytes[7], bytes[8], bytes[9], bytes[10],
                  bytes[11], bytes[12], bytes[13], bytes[14], bytes[15]);
    return out;
}

std::string path() { return Settings::folder() + "/settings.json"; }

std::string str(const Json& j, const char* key, const std::string& fallback) {
    auto it = j.find(key);
    return it != j.end() && it->is_string() && !it->get<std::string>().empty() ? it->get<std::string>() : fallback;
}

}  // namespace

std::string Settings::folder() { return "sdmc:/switch/RommSwitch"; }

Settings Settings::load() {
    Settings s;
    if (auto text = Storage::readText(path())) {
        Json j = Json::parse(*text, nullptr, false);
        if (j.is_object()) {
            s.server = str(j, "server", "");
            s.token = str(j, "token", "");
            s.username = str(j, "username", "");
            s.deviceId = str(j, "device_id", "");
            s.coresDir = str(j, "cores_dir", s.coresDir);
            s.romsDir = str(j, "roms_dir", s.romsDir);
            s.installToSystem = j.value("install_target", std::string("sd")) == "system";
            s.streamMode = j.value("play_mode", std::string("local")) == "stream";
            s.hwDecode = j.value("video_decoding", std::string("hardware")) != "software";
        }
    }
    if (s.deviceId.empty()) {
        s.deviceId = newDeviceId();
        s.save();
    }
    return s;
}

bool Settings::save() const {
    Json j = {
        {"server", server},       {"token", token},         {"username", username},
        {"device_id", deviceId},  {"cores_dir", coresDir},  {"roms_dir", romsDir},
        {"install_target", installToSystem ? "system" : "sd"},
        {"play_mode", streamMode ? "stream" : "local"},
        {"video_decoding", hwDecode ? "hardware" : "software"},
    };
    return Storage::writeTextAtomic(path(), j.dump(2));
}
