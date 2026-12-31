#include "hal/Privileges.h"

#include "common/Win32.h"

#include <cstddef>
#include <span>
#include <vector>

#pragma comment(lib, "advapi32.lib")

namespace tidal {

bool RemovePrivileges(HANDLE process)
{
    HANDLE opened = nullptr;
    if (!::OpenProcessToken(process, TOKEN_QUERY | TOKEN_ADJUST_PRIVILEGES, &opened)) return false;
    const UniqueHandle token(opened);

    DWORD size = 0;
    ::GetTokenInformation(token.get(), TokenPrivileges, nullptr, 0, &size);
    std::vector<std::byte> buffer(size);
    LUID harmless{};
    if (size < sizeof(TOKEN_PRIVILEGES) || !::GetTokenInformation(token.get(), TokenPrivileges, buffer.data(), size, &size) ||
        !::LookupPrivilegeValueW(nullptr, SE_CHANGE_NOTIFY_NAME, &harmless)) {
        return false;
    }
    auto* privileges = reinterpret_cast<TOKEN_PRIVILEGES*>(buffer.data());
    for (LUID_AND_ATTRIBUTES& privilege : std::span(privileges->Privileges, privileges->PrivilegeCount)) {
        const bool keep = privilege.Luid.LowPart == harmless.LowPart && privilege.Luid.HighPart == harmless.HighPart;
        privilege.Attributes = keep ? SE_PRIVILEGE_ENABLED : SE_PRIVILEGE_REMOVED;
    }
    // It also succeeds when it could not change all of them.
    return ::AdjustTokenPrivileges(token.get(), FALSE, privileges, 0, nullptr, nullptr) && ::GetLastError() == ERROR_SUCCESS;
}

} // namespace tidal
