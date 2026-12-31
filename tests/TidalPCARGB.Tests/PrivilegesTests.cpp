#include "Test.h"
#include "common/Win32.h"
#include "hal/Privileges.h"

#include <cstddef>
#include <vector>

using namespace tidal;

namespace {

DWORD CountPrivileges(HANDLE process)
{
    HANDLE opened = nullptr;
    CHECK(::OpenProcessToken(process, TOKEN_QUERY, &opened));
    const UniqueHandle token(opened);
    std::vector<std::byte> buffer(4096);
    DWORD size = 0;
    CHECK(::GetTokenInformation(token.get(), TokenPrivileges, buffer.data(), static_cast<DWORD>(buffer.size()), &size));
    return reinterpret_cast<const TOKEN_PRIVILEGES*>(buffer.data())->PrivilegeCount;
}

} // namespace

TEST(A_program_loses_its_special_rights)
{
    wchar_t command[] = L"cmd.exe /c exit 7";
    STARTUPINFOW startup{.cb = sizeof(startup)};
    PROCESS_INFORMATION started{};
    CHECK(::CreateProcessW(nullptr, command, nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr,
                           &startup, &started));
    const UniqueHandle process(started.hProcess);
    const UniqueHandle thread(started.hThread);
    const DWORD before = CountPrivileges(process.get());
    const bool removed = RemovePrivileges(process.get());
    const DWORD after = CountPrivileges(process.get());
    ::ResumeThread(thread.get());
    CHECK(::WaitForSingleObject(process.get(), 10'000) == WAIT_OBJECT_0);
    DWORD code = 0;
    CHECK(::GetExitCodeProcess(process.get(), &code) && code == 7); // It still runs.
    CHECK(removed && before > 1);
    CHECK_EQUAL(after, 1u);
}
