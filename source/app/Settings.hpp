#pragma once

#include <string>

// What RommSwitch remembers between launches, in sdmc:/switch/RommSwitch/settings.json.
//
// The Switch has no keystore for homebrew, so the device token is stored as plain text on
// the SD card. It is a per-device token: revoke it in RomM (Profile -> Devices) if the card
// is lost, or use "Sign out" which forgets it here.
struct Settings {
    std::string server;    // normalized address, "" = not set up
    std::string token;     // RomM client token, "" = not signed in
    std::string username;  // shown in the header
    std::string deviceId;  // stable per install, sent when pairing
    std::string coresDir = "sdmc:/retroarch/cores";
    std::string romsDir = "sdmc:/roms";
    bool installToSystem = false;  // Switch games: system memory instead of the SD card
    bool streamMode = false;       // play by streaming from RomM instead of RetroArch here
    bool hwDecode = true;          // stream video through NVDEC (else FFmpeg's software decoder)

    static std::string folder();
    static Settings load();
    bool save() const;
};
