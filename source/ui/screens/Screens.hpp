#pragma once

#include <memory>

#include "core/Models.hpp"

class Screen;

// One factory per screen, so screens only know each other by name.
namespace Screens {

std::shared_ptr<Screen> setup();
std::shared_ptr<Screen> pairing();
std::shared_ptr<Screen> home();
std::shared_ptr<Screen> platform(const Platform& platform);
std::shared_ptr<Screen> search();
// `preview` (from a list) shows the title and cover while the full record loads.
std::shared_ptr<Screen> game(const Rom& preview);
std::shared_ptr<Screen> settings();
// Streams `rom` from RomM's emulator container; `stateId` > 0 resumes that save state.
std::shared_ptr<Screen> stream(const Rom& rom, int stateId, const StreamContainer& container);

}  // namespace Screens
