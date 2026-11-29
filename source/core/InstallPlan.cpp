#include "core/InstallPlan.hpp"

#include <algorithm>

#include "core/SwitchFormats.hpp"

namespace {

int rank(const RomFile& f) {
    if (f.category.empty() || f.category == "game") return 0;
    if (f.category == "update" || f.category == "patch") return 1;
    if (f.category == "dlc") return 2;
    return 3;
}

}  // namespace

namespace InstallPlan {

std::vector<RomFile> filesToInstall(const Rom& rom) {
    std::vector<RomFile> out;
    for (const auto& f : rom.files) {
        if (SwitchFormats::isInstallable(f.fileName)) out.push_back(f);
    }
    if (out.empty() && rom.files.empty() && SwitchFormats::isInstallable(rom.fsName)) {
        out.push_back({0, rom.fsName, rom.fsSizeBytes, ""});
    }
    std::stable_sort(out.begin(), out.end(), [](const RomFile& a, const RomFile& b) {
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        return a.fileName < b.fileName;
    });
    return out;
}

std::string summary(const std::vector<RomFile>& files) {
    int games = 0, updates = 0, dlc = 0, other = 0;
    bool categorized = false;
    for (const auto& f : files) {
        categorized = categorized || !f.category.empty();
        switch (rank(f)) {
            case 0: ++games; break;
            case 1: ++updates; break;
            case 2: ++dlc; break;
            default: ++other; break;
        }
    }
    if (files.empty()) return "";
    if (!categorized) return files.size() == 1 ? "1 file" : std::to_string(files.size()) + " files";
    std::vector<std::string> parts;
    if (games == 1) parts.push_back("Base game");
    if (games > 1) parts.push_back(std::to_string(games) + " games");
    if (updates) parts.push_back(std::to_string(updates) + (updates == 1 ? " update" : " updates"));
    if (dlc) parts.push_back(std::to_string(dlc) + " DLC");
    if (other) parts.push_back(std::to_string(other) + (other == 1 ? " other file" : " other files"));
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) out += (i ? " + " : "") + parts[i];
    return out;
}

}  // namespace InstallPlan
