#include "app/Storage.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace Storage {

bool exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

bool isDirectory(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string parentOf(const std::string& path) {
    auto slash = path.find_last_of('/');
    if (slash == std::string::npos) return "";
    // Keep "sdmc:/" whole.
    if (slash > 0 && path[slash - 1] == ':') return path.substr(0, slash + 1);
    return path.substr(0, slash);
}

bool makeDirs(const std::string& path) {
    if (path.empty() || isDirectory(path)) return true;
    std::string parent = parentOf(path);
    if (!parent.empty() && parent != path && !makeDirs(parent)) return false;
    if (mkdir(path.c_str(), 0777) == 0 || errno == EEXIST) return isDirectory(path);
    return false;
}

bool removeTree(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return true;
    if (!S_ISDIR(st.st_mode)) return std::remove(path.c_str()) == 0;
    if (DIR* dir = opendir(path.c_str())) {
        while (dirent* e = readdir(dir)) {
            std::string name = e->d_name;
            if (name == "." || name == "..") continue;
            removeTree(path + "/" + name);
        }
        closedir(dir);
    }
    return rmdir(path.c_str()) == 0;
}

int64_t sizeOf(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return 0;
    if (!S_ISDIR(st.st_mode)) return static_cast<int64_t>(st.st_size);
    int64_t total = 0;
    if (DIR* dir = opendir(path.c_str())) {
        while (dirent* e = readdir(dir)) {
            std::string name = e->d_name;
            if (name == "." || name == "..") continue;
            total += sizeOf(path + "/" + name);
        }
        closedir(dir);
    }
    return total;
}

std::optional<std::string> readText(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

bool writeTextAtomic(const std::string& path, const std::string& text) {
    makeDirs(parentOf(path));
    std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << text;
        out.flush();
        if (!out) return false;
    }
    // FAT's rename doesn't replace an existing file.
    std::remove(path.c_str());
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

}  // namespace Storage
