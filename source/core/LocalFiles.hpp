#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Pure rules for where downloaded games go on the SD card and which file RetroArch opens.
namespace LocalFiles {

// A file name the SD card (FAT32/exFAT) accepts: no \ / : * ? " < > | or control
// characters, no trailing dots or spaces, never empty.
std::string safeFileName(const std::string& name);

// A zip entry path that stays inside the extraction folder, with each segment made safe,
// or nullopt for absolute paths, ".." segments and macOS metadata (__MACOSX, ._*).
std::optional<std::string> safeEntryPath(const std::string& entry);

struct Candidate {
    std::string path;  // relative to the game's folder
    int64_t size = 0;
};

// The file to hand to RetroArch from a multi-file game: a playlist or disc index first
// (.m3u, .cue, .gdi, .ccd, .cdi, .toc), then disc images (.chd, .pbp, .iso, .bin), then the
// largest file that isn't a document or image. nullopt when nothing is launchable.
std::optional<std::string> chooseLaunchFile(const std::vector<Candidate>& files);

// "sdmc:/roms/snes/Game.sfc" -> "/roms/snes/Game.sfc": the form RetroArch on the Switch uses.
std::string withoutDevice(const std::string& path);

}  // namespace LocalFiles
