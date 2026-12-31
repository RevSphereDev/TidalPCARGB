#include "hal/SystemInfo.h"

#include "common/Win32.h"

#include <tlhelp32.h>

#include <cstring>

namespace tidal {

namespace {

constexpr uint8_t kTypeBaseboard = 2;
constexpr uint8_t kTypeMemoryDevice = 17;
constexpr uint8_t kTypeEnd = 127;

std::string Trim(std::string text)
{
    const size_t first = text.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(' ') - first + 1);
}

} // namespace

SystemInfo ParseSmbios(std::span<const uint8_t> structures)
{
    SystemInfo info;
    size_t position = 0;

    // Each structure is a fixed part (type, length, handle, fields) followed by its strings,
    // each ending in a zero byte, with one extra zero byte after the last.
    while (position + 4 <= structures.size()) {
        const uint8_t type = structures[position];
        const uint8_t length = structures[position + 1];
        if (length < 4 || position + length > structures.size()) break;
        const auto fields = structures.subspan(position, length);

        std::vector<std::string> strings;
        size_t cursor = position + length;
        while (cursor < structures.size() && structures[cursor] != 0) {
            const auto* start = reinterpret_cast<const char*>(structures.data() + cursor);
            const size_t size = ::strnlen(start, structures.size() - cursor);
            strings.emplace_back(start, size);
            cursor += size + 1;
        }
        position = cursor + (strings.empty() ? 2 : 1);

        // Fields refer to strings by number, starting at 1.
        const auto text = [&](size_t offset) -> std::string {
            if (offset >= fields.size()) return {};
            const uint8_t number = fields[offset];
            return number == 0 || number > strings.size() ? std::string{} : Trim(strings[number - 1]);
        };

        if (type == kTypeBaseboard && info.boardName.empty()) {
            info.boardVendor = text(0x04);
            info.boardName = text(0x05);
        } else if (type == kTypeMemoryDevice && fields.size() > 0x1A) {
            const uint16_t size = static_cast<uint16_t>(fields[0x0C] | (fields[0x0D] << 8));
            if (size != 0) info.memory.push_back({.slot = text(0x10), .partNumber = text(0x1A)});
        } else if (type == kTypeEnd) {
            break;
        }
    }
    return info;
}

SystemInfo ReadSystemInfo()
{
    constexpr DWORD kProvider = 'RSMB';
    constexpr size_t kHeaderSize = 8;

    const UINT size = ::GetSystemFirmwareTable(kProvider, 0, nullptr, 0);
    if (size <= kHeaderSize) return {};
    std::vector<uint8_t> buffer(size);
    if (::GetSystemFirmwareTable(kProvider, 0, buffer.data(), size) != size) return {};
    return ParseSmbios(std::span(buffer).subspan(kHeaderSize));
}

std::vector<std::string> RunningProcesses()
{
    const UniqueHandle snapshot(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!IsValid(snapshot)) return {};

    std::vector<std::string> names;
    PROCESSENTRY32W entry{.dwSize = sizeof(PROCESSENTRY32W)};
    for (BOOL more = ::Process32FirstW(snapshot.get(), &entry); more; more = ::Process32NextW(snapshot.get(), &entry)) {
        names.push_back(Narrow(entry.szExeFile));
    }
    return names;
}

} // namespace tidal
