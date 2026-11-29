#pragma once

#include <optional>
#include <string>

#include "core/Dates.hpp"

// The Switch-specific services the screens need, in one place.
namespace System {

// The console's nickname from System Settings ("" when unavailable).
std::string deviceNickname();

// Today in the console's own time zone.
Dates::Ymd today();

enum class KeyboardKind { Text, Url };

// Shows the system keyboard; nullopt when the player cancels. Blocks until it closes.
std::optional<std::string> keyboard(const std::string& header, const std::string& guide, const std::string& initial,
                                    KeyboardKind kind = KeyboardKind::Text);

// True when this NRO can start another one (running from the Homebrew Menu).
bool canChainLoad();

// Asks the Homebrew Menu loader to start RetroArch's core with the game once RommSwitch
// exits. "" on success, or the reason it can't.
std::string queueRetroArch(const std::string& corePath, const std::string& romPath);

// True when the program runs as an applet (album) rather than as a full application.
// Applet mode has far less memory, which matters for some cores.
bool isAppletMode();

// Keeps the console from dimming or sleeping during a long download or install.
void keepAwake(bool on);

}  // namespace System
