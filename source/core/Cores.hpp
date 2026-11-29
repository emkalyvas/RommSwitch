#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

// Which RetroArch core plays which RomM system on the Switch.
//
// In local mode RommSwitch downloads the ROM and hands it to a RetroArch core
// (*_libretro_libnx.nro): the Switch is strong enough to emulate these systems itself.
namespace Cores {

struct Core {
    std::string id;     // libretro core name, e.g. "snes9x"
    std::string label;  // shown to the player, e.g. "Snes9x"
};

// RetroArch's default core folder on the SD card.
inline const char* DEFAULT_CORES_DIR = "sdmc:/retroarch/cores";

// Candidate cores for a system, best first. Matched on the platform's slug or fs_slug
// (RomM's folder name), since servers name some systems differently. Empty = not
// playable on the Switch (PS2, GameCube, 3DS, Switch...).
std::vector<Core> candidates(const std::string& slug, const std::string& fsSlug = "");

bool isPlayable(const std::string& slug, const std::string& fsSlug = "");

// Nintendo Switch itself: games RommSwitch installs instead of running in RetroArch.
bool isSwitchSystem(const std::string& slug, const std::string& fsSlug = "");

// "<dir>/<id>_libretro_libnx.nro".
std::string corePath(const std::string& coresDir, const std::string& coreId);

// The first candidate whose .nro exists, according to `exists`.
std::optional<Core> pickInstalled(const std::string& slug, const std::string& fsSlug, const std::string& coresDir,
                                  const std::function<bool(const std::string&)>& exists);

}  // namespace Cores
