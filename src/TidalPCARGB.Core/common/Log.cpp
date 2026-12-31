#include "common/Log.h"

#include "common/Win32.h"

#include <cstdio>
#include <fstream>
#include <mutex>

namespace tidal {

namespace {

constexpr uintmax_t kMaxLogBytes = 1024 * 1024;

std::mutex g_mutex;
std::ofstream g_file;
bool g_echo = false;

const char* LevelName(LogLevel level)
{
    switch (level) {
    case LogLevel::Warning: return "WARN ";
    case LogLevel::Error: return "ERROR";
    default: return "INFO ";
    }
}

} // namespace

void InitLog(const std::filesystem::path& file, bool echoToConsole)
{
    const std::scoped_lock lock(g_mutex);
    g_echo = echoToConsole;

    std::error_code ignored;
    std::filesystem::create_directories(file.parent_path(), ignored);

    // Keep one previous log instead of growing forever.
    if (std::filesystem::file_size(file, ignored) > kMaxLogBytes && !ignored) {
        auto previous = file;
        previous += ".old";
        std::filesystem::rename(file, previous, ignored);
    }
    g_file.open(file, std::ios::app | std::ios::binary);
}

void Log(LogLevel level, std::string_view message)
{
    SYSTEMTIME now{};
    ::GetLocalTime(&now);
    const std::string line =
        std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03} {} {}\n", now.wYear, now.wMonth, now.wDay, now.wHour,
                    now.wMinute, now.wSecond, now.wMilliseconds, LevelName(level), message);

    const std::scoped_lock lock(g_mutex);
    if (g_file.is_open()) {
        g_file << line;
        g_file.flush();
    }
    if (g_echo) std::fputs(line.c_str(), stdout);
    ::OutputDebugStringW(Widen(line).c_str());
}

} // namespace tidal
