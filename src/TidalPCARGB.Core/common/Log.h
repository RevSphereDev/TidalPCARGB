#pragma once
#include <filesystem>
#include <format>
#include <string_view>

namespace tidal {

enum class LogLevel { Info, Warning, Error };

// Until this is called, messages go only to the debugger. `file` can be empty.
void InitLog(const std::filesystem::path& file, bool echoToConsole);

void Log(LogLevel level, std::string_view message);

template <class... Args>
void LogInfo(std::format_string<Args...> format, Args&&... args)
{
    Log(LogLevel::Info, std::format(format, std::forward<Args>(args)...));
}

template <class... Args>
void LogWarning(std::format_string<Args...> format, Args&&... args)
{
    Log(LogLevel::Warning, std::format(format, std::forward<Args>(args)...));
}

template <class... Args>
void LogError(std::format_string<Args...> format, Args&&... args)
{
    Log(LogLevel::Error, std::format(format, std::forward<Args>(args)...));
}

} // namespace tidal
