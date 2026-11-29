#include "core/Cores.hpp"

#include <algorithm>
#include <cctype>

namespace {

struct System {
    std::vector<const char*> slugs;
    std::vector<Cores::Core> cores;
};

// Slugs: RomM's own platform slugs first, then IGDB / folder-name variants seen in the wild.
// Cores: names from the libretro buildbot's nintendo/switch/libnx folder, best first.
const std::vector<System>& systems() {
    static const std::vector<System> table = {
        {{"nes", "famicom"}, {{"mesen", "Mesen"}, {"fceumm", "FCEUmm"}, {"nestopia", "Nestopia"}, {"quicknes", "QuickNES"}}},
        {{"fds", "famicom-disk-system"}, {{"mesen", "Mesen"}, {"fceumm", "FCEUmm"}, {"nestopia", "Nestopia"}}},
        {{"snes", "sfam", "super-famicom", "satellaview", "super-nintendo"},
         {{"snes9x", "Snes9x"}, {"bsnes", "bsnes"}, {"snes9x2010", "Snes9x 2010"}}},
        {{"n64", "nintendo-64"}, {{"mupen64plus_next", "Mupen64Plus-Next"}, {"parallel_n64", "ParaLLEl N64"}}},
        {{"gb", "game-boy"}, {{"gambatte", "Gambatte"}, {"sameboy", "SameBoy"}, {"gearboy", "Gearboy"}, {"mgba", "mGBA"}}},
        {{"gbc", "game-boy-color"},
         {{"gambatte", "Gambatte"}, {"sameboy", "SameBoy"}, {"gearboy", "Gearboy"}, {"mgba", "mGBA"}}},
        {{"gba", "game-boy-advance"}, {{"mgba", "mGBA"}, {"vba_next", "VBA Next"}, {"gpsp", "gpSP"}, {"vbam", "VBA-M"}}},
        {{"nds", "nintendo-ds"}, {{"melonds", "melonDS"}, {"desmume", "DeSmuME"}}},
        {{"virtualboy", "virtual-boy", "vb"}, {{"mednafen_vb", "Beetle VB"}}},
        {{"pokemon-mini"}, {{"pokemini", "PokeMini"}}},
        {{"genesis", "megadrive", "genesis-slash-megadrive", "mega-drive", "md"},
         {{"genesis_plus_gx", "Genesis Plus GX"}, {"picodrive", "PicoDrive"}}},
        {{"sms", "master-system", "mastersystem"},
         {{"genesis_plus_gx", "Genesis Plus GX"}, {"picodrive", "PicoDrive"}, {"gearsystem", "Gearsystem"}}},
        {{"gamegear", "game-gear", "gg"}, {{"genesis_plus_gx", "Genesis Plus GX"}, {"gearsystem", "Gearsystem"}}},
        {{"sg1000", "sg-1000"}, {{"genesis_plus_gx", "Genesis Plus GX"}, {"gearsystem", "Gearsystem"}}},
        {{"segacd", "sega-cd", "mega-cd", "megacd"}, {{"genesis_plus_gx", "Genesis Plus GX"}, {"picodrive", "PicoDrive"}}},
        {{"sega32", "sega32x", "32x", "sega-32x"}, {{"picodrive", "PicoDrive"}}},
        {{"saturn", "sega-saturn"}, {{"yabasanshiro", "YabaSanshiro"}, {"yabause", "Yabause"}}},
        {{"dc", "dreamcast"}, {{"flycast", "Flycast"}}},
        {{"psx", "ps", "ps1", "playstation"},
         {{"pcsx_rearmed", "PCSX ReARMed"}, {"swanstation", "SwanStation"}, {"mednafen_psx", "Beetle PSX"}}},
        {{"psp"}, {{"ppsspp", "PPSSPP"}}},
        {{"tg16", "turbografx16--1", "turbografx-16-slash-pc-engine", "pc-engine", "pce", "turbografx16"},
         {{"mednafen_pce_fast", "Beetle PCE Fast"}, {"mednafen_pce", "Beetle PCE"}, {"mednafen_supergrafx", "Beetle SuperGrafx"}}},
        {{"turbografx-cd", "tg-cd", "pce-cd", "pc-engine-cd", "pcecd"},
         {{"mednafen_pce_fast", "Beetle PCE Fast"}, {"mednafen_pce", "Beetle PCE"}}},
        {{"supergrafx"}, {{"mednafen_supergrafx", "Beetle SuperGrafx"}}},
        {{"ngp", "neo-geo-pocket"}, {{"mednafen_ngp", "Beetle NeoPop"}, {"race", "RACE"}}},
        {{"ngpc", "neo-geo-pocket-color"}, {{"mednafen_ngp", "Beetle NeoPop"}, {"race", "RACE"}}},
        {{"wonderswan", "ws"}, {{"mednafen_wswan", "Beetle Cygne"}}},
        {{"wonderswan-color", "wsc"}, {{"mednafen_wswan", "Beetle Cygne"}}},
        {{"lynx", "atari-lynx"}, {{"handy", "Handy"}, {"mednafen_lynx", "Beetle Lynx"}}},
        {{"atari2600", "atari-2600"}, {{"stella2014", "Stella 2014"}, {"stella", "Stella"}}},
        {{"atari5200", "atari-5200"}, {{"a5200", "a5200"}, {"atari800", "Atari800"}}},
        {{"atari7800", "atari-7800"}, {{"prosystem", "ProSystem"}}},
        {{"jaguar", "atari-jaguar"}, {{"virtualjaguar", "Virtual Jaguar"}}},
        {{"arcade", "mame", "fbneo", "neogeoaes", "neogeomvs", "neo-geo", "neogeo", "cps1", "cps2", "cps3"},
         {{"fbneo", "FinalBurn Neo"}, {"mame2003_plus", "MAME 2003-Plus"}, {"mame2003", "MAME 2003"}}},
        {{"neo-geo-cd", "neogeocd"}, {{"neocd", "NeoCD"}}},
        {{"3do"}, {{"opera", "Opera"}}},
        {{"msx", "msx2"}, {{"bluemsx", "blueMSX"}, {"fmsx", "fMSX"}}},
        {{"colecovision", "coleco"}, {{"gearcoleco", "Gearcoleco"}, {"bluemsx", "blueMSX"}}},
        {{"intellivision"}, {{"freeintv", "FreeIntv"}}},
        {{"vectrex"}, {{"vecx", "vecx"}}},
        {{"c64", "commodore-64"}, {{"vice_x64", "VICE x64"}, {"vice_x64sc", "VICE x64sc"}}},
        {{"amiga", "commodore-amiga"}, {{"puae", "PUAE"}}},
        {{"dos", "ms-dos", "pc-dos"}, {{"dosbox_pure", "DOSBox Pure"}}},
        {{"zxs", "zx-spectrum", "zxspectrum", "sinclair-zx81"}, {{"fuse", "Fuse"}}},
        {{"acpc", "amstrad-cpc", "cpc"}, {{"cap32", "Caprice32"}}},
        {{"odyssey-2", "odyssey-2-slash-videopac-g7000", "videopac"}, {{"o2em", "O2EM"}}},
        {{"fairchild-channel-f", "channelf"}, {{"freechaf", "FreeChaF"}}},
    };
    return table;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

const System* find(const std::string& slug, const std::string& fsSlug) {
    std::string a = lower(slug), b = lower(fsSlug);
    // The canonical slug wins over the folder name, so a "snes" folder holding SFC games
    // still matches on its slug first.
    for (const std::string& key : {a, b}) {
        if (key.empty()) continue;
        for (const auto& sys : systems()) {
            for (const char* s : sys.slugs) {
                if (key == s) return &sys;
            }
        }
    }
    return nullptr;
}

}  // namespace

namespace Cores {

std::vector<Core> candidates(const std::string& slug, const std::string& fsSlug) {
    const System* sys = find(slug, fsSlug);
    return sys ? sys->cores : std::vector<Core>{};
}

bool isPlayable(const std::string& slug, const std::string& fsSlug) { return find(slug, fsSlug) != nullptr; }

bool isSwitchSystem(const std::string& slug, const std::string& fsSlug) {
    for (const std::string& key : {lower(slug), lower(fsSlug)}) {
        if (key == "switch" || key == "nintendo-switch" || key == "nsw" || key == "ns") return true;
    }
    return false;
}

std::string corePath(const std::string& coresDir, const std::string& coreId) {
    std::string dir = coresDir;
    while (!dir.empty() && dir.back() == '/') dir.pop_back();
    return dir + "/" + coreId + "_libretro_libnx.nro";
}

std::optional<Core> pickInstalled(const std::string& slug, const std::string& fsSlug, const std::string& coresDir,
                                  const std::function<bool(const std::string&)>& exists) {
    for (const auto& core : candidates(slug, fsSlug)) {
        if (exists(corePath(coresDir, core.id))) return core;
    }
    return std::nullopt;
}

}  // namespace Cores
