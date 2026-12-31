#include "hal/ScreenHelper.h"

#include "common/Win32.h"

#include <userenv.h>
#include <wtsapi32.h>

#include <format>
#include <span>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "userenv.lib")
#pragma comment(lib, "wtsapi32.lib")

namespace tidal {

namespace {

bool RunsAsService()
{
    DWORD session = 0;
    return ::ProcessIdToSessionId(::GetCurrentProcessId(), &session) && session == 0;
}

// Of the person who uses the PC right now, also through Remote Desktop.
UniqueHandle ActiveUser(std::string& error)
{
    error = "nobody is signed in";
    WTS_SESSION_INFOW* sessions = nullptr;
    DWORD count = 0;
    if (!::WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &sessions, &count)) return {};
    UniqueHandle user;
    for (const WTS_SESSION_INFOW& session : std::span(sessions, count)) {
        HANDLE token = nullptr;
        if (session.State != WTSActive) continue;
        if (::WTSQueryUserToken(session.SessionId, &token)) {
            user.reset(token);
            break;
        }
        // Without a token, nobody has signed in there yet.
        if (const DWORD code = ::GetLastError(); code != ERROR_NO_TOKEN) error = "no access to the signed-in user: " + Win32Message(code);
    }
    ::WTSFreeMemory(sessions);
    return user;
}

} // namespace

bool StartScreenHelper(const std::filesystem::path& program, const std::wstring& pipe, std::string& error)
{
    std::wstring command = std::format(L"\"{}\" \"{}\"", program.native(), pipe);
    const std::wstring folder = program.parent_path().native();
    wchar_t desktop[] = L"winsta0\\default";
    STARTUPINFOW startup{.cb = sizeof(startup), .lpDesktop = desktop};
    PROCESS_INFORMATION process{};
    BOOL started = FALSE;
    if (RunsAsService()) {
        const UniqueHandle user = ActiveUser(error);
        if (!user) return false;
        void* environment = nullptr; // Of that person, not of the service
        if (!::CreateEnvironmentBlock(&environment, user.get(), FALSE)) environment = nullptr;
        started = environment != nullptr &&
                  ::CreateProcessAsUserW(user.get(), program.c_str(), command.data(), nullptr, nullptr, FALSE,
                                         CREATE_UNICODE_ENVIRONMENT, environment, folder.c_str(), &startup, &process);
        const DWORD code = ::GetLastError();
        if (environment != nullptr) ::DestroyEnvironmentBlock(environment);
        ::SetLastError(code);
    } else {
        started = ::CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(),
                                   &startup, &process);
    }
    if (!started) {
        error = std::format("{} did not start: {}", Narrow(program.filename().native()), Win32Message(::GetLastError()));
        return false;
    }
    ::CloseHandle(process.hThread);
    ::CloseHandle(process.hProcess);
    return true;
}

} // namespace tidal
