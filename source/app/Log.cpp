#include "app/Log.hpp"

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>

#include "app/Settings.hpp"
#include "app/Storage.hpp"

namespace {
std::mutex g_mutex;
FILE* g_file = nullptr;
}  // namespace

namespace Log {

void open() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file) return;
    std::string path = Settings::folder() + "/rommswitch.log";
    Storage::makeDirs(Settings::folder());
    bool restart = Storage::sizeOf(path) > 256 * 1024;
    g_file = std::fopen(path.c_str(), restart ? "w" : "a");
}

void line(const char* fmt, ...) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_file) return;
    std::time_t t = std::time(nullptr);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", std::gmtime(&t));
    std::fprintf(g_file, "%s ", stamp);
    va_list args;
    va_start(args, fmt);
    std::vfprintf(g_file, fmt, args);
    va_end(args);
    std::fputc('\n', g_file);
    std::fflush(g_file);
}

}  // namespace Log
