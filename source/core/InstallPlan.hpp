#pragma once

#include <string>
#include <vector>

#include "core/Models.hpp"

// Which files of a RomM Switch game to install, in what order. Pure, unit-tested.
namespace InstallPlan {

// The NSP/NSZ/XCI/XCZ files of a game: base game first, then updates, then DLC, then the
// rest, each by name. A game whose detailed record lists no files falls back to its own
// file (id 0 = use the whole-game download URL).
std::vector<RomFile> filesToInstall(const Rom& rom);

// "Base game", "Base game + 1 update + 2 DLC", or "3 files" when RomM has no categories.
std::string summary(const std::vector<RomFile>& files);

}  // namespace InstallPlan
