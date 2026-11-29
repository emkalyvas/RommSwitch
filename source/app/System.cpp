#include "app/System.hpp"

#include <switch.h>

#include <ctime>

#include "core/LocalFiles.hpp"

namespace System {

std::string deviceNickname() {
    std::string out;
    if (R_SUCCEEDED(setsysInitialize())) {
        SetSysDeviceNickName nick = {};
        if (R_SUCCEEDED(setsysGetDeviceNickname(&nick))) out = nick.nickname;
        setsysExit();
    }
    return out;
}

Dates::Ymd today() {
    u64 now = 0;
    if (R_SUCCEEDED(timeGetCurrentTime(TimeType_UserSystemClock, &now))) {
        TimeCalendarTime cal = {};
        TimeCalendarAdditionalInfo info = {};
        if (R_SUCCEEDED(timeToCalendarTimeWithMyRule(now, &cal, &info))) return {cal.year, cal.month, cal.day};
    }
    std::time_t t = std::time(nullptr);
    std::tm* tm = std::gmtime(&t);
    return {tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday};
}

std::optional<std::string> keyboard(const std::string& header, const std::string& guide, const std::string& initial,
                                    KeyboardKind kind) {
    SwkbdConfig kbd;
    if (R_FAILED(swkbdCreate(&kbd, 0))) return std::nullopt;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetHeaderText(&kbd, header.c_str());
    swkbdConfigSetGuideText(&kbd, guide.c_str());
    swkbdConfigSetInitialText(&kbd, initial.c_str());
    swkbdConfigSetStringLenMax(&kbd, 255);
    if (kind == KeyboardKind::Url) {
        // QWERTY with "/" and ":" one press away, and no autocorrect.
        swkbdConfigSetType(&kbd, SwkbdType_QWERTY);
        swkbdConfigSetLeftOptionalSymbolKey(&kbd, "/");
        swkbdConfigSetRightOptionalSymbolKey(&kbd, ":");
        swkbdConfigSetKeySetDisableBitmask(&kbd, SwkbdKeyDisableBitmask_Space);
    }
    char out[256] = {0};
    Result rc = swkbdShow(&kbd, out, sizeof out);
    swkbdClose(&kbd);
    if (R_FAILED(rc)) return std::nullopt;
    return std::string(out);
}

bool canChainLoad() { return envHasNextLoad(); }

std::string queueRetroArch(const std::string& corePath, const std::string& romPath) {
    if (!envHasNextLoad())
        return "RommSwitch can't start RetroArch from here. Open RommSwitch from the Homebrew Menu.";
    // argv[0] is the core itself; RetroArch's Switch build opens argv[1] as the content.
    std::string args = "\"" + corePath + "\" \"" + LocalFiles::withoutDevice(romPath) + "\"";
    if (R_FAILED(envSetNextLoad(corePath.c_str(), args.c_str()))) return "The Homebrew Menu refused to start RetroArch.";
    return "";
}

void keepAwake(bool on) {
    appletSetMediaPlaybackState(on);
    appletSetAutoSleepDisabled(on);
}

bool isAppletMode() {
    AppletType type = appletGetAppletType();
    return type != AppletType_Application && type != AppletType_SystemApplication;
}

}  // namespace System
