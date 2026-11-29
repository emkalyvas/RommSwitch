#pragma once

#include <cstdint>
#include <optional>
#include <string>

// File helpers over POSIX calls (newlib's sdmc: device on the Switch).
namespace Storage {

bool exists(const std::string& path);
bool isDirectory(const std::string& path);
// mkdir -p; true when the folder exists afterwards.
bool makeDirs(const std::string& path);
std::string parentOf(const std::string& path);
// Deletes a file or a folder tree.
bool removeTree(const std::string& path);
// Total bytes of a file or a folder tree.
int64_t sizeOf(const std::string& path);

std::optional<std::string> readText(const std::string& path);
// Writes to "<path>.tmp" then renames, so a crash never leaves half a file.
bool writeTextAtomic(const std::string& path, const std::string& text);

}  // namespace Storage
