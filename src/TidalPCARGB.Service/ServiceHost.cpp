#include "ServiceHost.h"

#include "App.h"
#include "ProtectedFolder.h"
#include "common/Log.h"
#include "common/Win32.h"

#include <format>

#pragma comment(lib, "advapi32.lib")

namespace tidal {

namespace {

constexpr const wchar_t* kServiceName = L"TidalPCARGB";
constexpr const wchar_t* kDisplayName = L"TidalPCARGB Lighting";
constexpr const wchar_t* kDescription = L"Controls the RGB lighting of this PC.";
constexpr DWORD kPatienceMs = 15000; // How long starting or stopping may take before Windows worries.

struct ServiceHandleCloser {
    using pointer = SC_HANDLE;
    void operator()(SC_HANDLE handle) const noexcept { ::CloseServiceHandle(handle); }
};
using UniqueServiceHandle = std::unique_ptr<SC_HANDLE, ServiceHandleCloser>;

SERVICE_STATUS_HANDLE g_statusHandle = nullptr;
HANDLE g_stop = nullptr;

void Report(DWORD state, DWORD error = NO_ERROR)
{
    SERVICE_STATUS status{.dwServiceType = SERVICE_WIN32_OWN_PROCESS, .dwCurrentState = state, .dwWin32ExitCode = error};
    if (state == SERVICE_RUNNING) status.dwControlsAccepted = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN;
    if (state == SERVICE_START_PENDING || state == SERVICE_STOP_PENDING) status.dwWaitHint = kPatienceMs;
    ::SetServiceStatus(g_statusHandle, &status);
}

DWORD WINAPI OnControl(DWORD control, DWORD, void*, void*)
{
    switch (control) {
    case SERVICE_CONTROL_STOP:
    case SERVICE_CONTROL_SHUTDOWN:
        Report(SERVICE_STOP_PENDING);
        ::SetEvent(g_stop);
        return NO_ERROR;
    case SERVICE_CONTROL_INTERROGATE:
        return NO_ERROR;
    default:
        return ERROR_CALL_NOT_IMPLEMENTED;
    }
}

// For problems that happen before there is a log file.
void WriteToEventLog(const std::string& message)
{
    const HANDLE log = ::RegisterEventSourceW(nullptr, kServiceName);
    if (log == nullptr) return;
    const std::wstring text = Widen(message);
    const wchar_t* texts[]{text.c_str()};
    ::ReportEventW(log, EVENTLOG_ERROR_TYPE, 0, 1, nullptr, 1, 0, texts, nullptr);
    ::DeregisterEventSource(log);
}

void WINAPI ServiceMain(DWORD, LPWSTR*)
{
    g_statusHandle = ::RegisterServiceCtrlHandlerExW(kServiceName, OnControl, nullptr);
    if (g_statusHandle == nullptr) return;
    Report(SERVICE_START_PENDING);

    std::string error;
    const std::filesystem::path folder = ServiceDataFolder();
    if (!PrepareProtectedFolder(folder, error)) {
        WriteToEventLog(error);
        Report(SERVICE_STOPPED, ERROR_ACCESS_DENIED);
        return;
    }
    InitLog(folder / L"service.log", /*echo*/ false);

    App app(folder, /*requestStop*/ {});
    if (!app.Start(error)) {
        WriteToEventLog(error);
        Report(SERVICE_STOPPED, ERROR_SERVICE_ALREADY_RUNNING);
        return;
    }
    Report(SERVICE_RUNNING);
    ::WaitForSingleObject(g_stop, INFINITE);
    app.Stop();
    Report(SERVICE_STOPPED);
}

UniqueServiceHandle OpenManager(DWORD access, std::string& error)
{
    UniqueServiceHandle manager(::OpenSCManagerW(nullptr, nullptr, access));
    if (!manager) error = "Cannot reach the Windows service manager: " + Win32Message(::GetLastError());
    return manager;
}

} // namespace

bool RunAsService()
{
    g_stop = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const SERVICE_TABLE_ENTRYW table[]{{const_cast<LPWSTR>(kServiceName), ServiceMain}, {nullptr, nullptr}};
    return ::StartServiceCtrlDispatcherW(table) != FALSE;
}

bool InstallService(std::string& error)
{
    const UniqueServiceHandle manager = OpenManager(SC_MANAGER_CREATE_SERVICE, error);
    if (!manager) return false;

    // The service runs as SYSTEM. If normal users could replace its program file, any program
    // could become SYSTEM that way.
    if (!IsProtected(ProgramFolder())) {
        error = std::format("{} can be changed by normal users. Copy the program to a folder under Program Files first",
                            Narrow(ProgramFolder().wstring()));
        return false;
    }

    // In quotes, because of the space in "Program Files".
    const std::wstring command = std::format(L"\"{}\"", (ProgramFolder() / L"TidalPCARGB.Service.exe").wstring());
    const UniqueServiceHandle service(::CreateServiceW(
        manager.get(), kServiceName, kDisplayName, SERVICE_CHANGE_CONFIG | SERVICE_START, SERVICE_WIN32_OWN_PROCESS,
        SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, command.c_str(), nullptr, nullptr, nullptr, nullptr, nullptr));
    if (!service) {
        error = "Cannot create the service: " + Win32Message(::GetLastError());
        return false;
    }

    SERVICE_DESCRIPTIONW description{.lpDescription = const_cast<LPWSTR>(kDescription)};
    ::ChangeServiceConfig2W(service.get(), SERVICE_CONFIG_DESCRIPTION, &description);

    // Restart after a crash: twice, then stay off until the next start of Windows.
    SC_ACTION actions[]{{SC_ACTION_RESTART, 5000}, {SC_ACTION_RESTART, 30000}, {SC_ACTION_NONE, 0}};
    SERVICE_FAILURE_ACTIONSW failure{.dwResetPeriod = 24 * 60 * 60, .cActions = 3, .lpsaActions = actions};
    ::ChangeServiceConfig2W(service.get(), SERVICE_CONFIG_FAILURE_ACTIONS, &failure);

    // Drop all privileges of SYSTEM except the one that every program has, and the three that Windows requires to
    // start TidalPCARGB.Screen.exe for the signed-in user.
    wchar_t privileges[] = SE_CHANGE_NOTIFY_NAME L"\0" SE_TCB_NAME L"\0" SE_ASSIGNPRIMARYTOKEN_NAME L"\0" SE_INCREASE_QUOTA_NAME L"\0";
    SERVICE_REQUIRED_PRIVILEGES_INFOW required{.pmszRequiredPrivileges = privileges};
    ::ChangeServiceConfig2W(service.get(), SERVICE_CONFIG_REQUIRED_PRIVILEGES_INFO, &required);

    if (!::StartServiceW(service.get(), 0, nullptr)) {
        error = "The service was installed but did not start: " + Win32Message(::GetLastError());
        return false;
    }
    return true;
}

bool UninstallService(std::string& error)
{
    const UniqueServiceHandle manager = OpenManager(SC_MANAGER_CONNECT, error);
    if (!manager) return false;
    const UniqueServiceHandle service(::OpenServiceW(manager.get(), kServiceName, SERVICE_STOP | SERVICE_QUERY_STATUS | DELETE));
    if (!service) {
        error = "Cannot open the service: " + Win32Message(::GetLastError());
        return false;
    }

    SERVICE_STATUS status{};
    if (::ControlService(service.get(), SERVICE_CONTROL_STOP, &status)) {
        for (DWORD waited = 0; waited < kPatienceMs; waited += 100) {
            if (!::QueryServiceStatus(service.get(), &status) || status.dwCurrentState == SERVICE_STOPPED) break;
            ::Sleep(100);
        }
    }
    if (!::DeleteService(service.get())) {
        error = "Cannot remove the service: " + Win32Message(::GetLastError());
        return false;
    }
    return true;
}

} // namespace tidal
