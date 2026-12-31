// Sends the average colors of the screen to the lighting service, which cannot see the screen itself. The service
// starts this program when a light needs the colors. It ends by itself when no light does any more. Its icon next to
// the clock shows the user that the screen is being read.
#include "ScreenReader.h"
#include "common/Win32.h"
#include "engine/SettingsJson.h"

#include <shellapi.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")

using namespace tidal;
using namespace std::chrono_literals;

namespace {

constexpr auto kFrameTime = 33ms;  // 30 times per second at most
constexpr auto kNews = 500ms;      // Asks this often whether to go on, also when nothing changes
constexpr auto kRetry = 1s;
constexpr UINT kTrayMessage = WM_APP;
constexpr UINT kConnected = WM_APP + 1;
constexpr UINT kTrayIcon = 1;
constexpr UINT_PTR kOpenApp = 1;
constexpr const wchar_t* kTitle = L"TidalPCARGB";

class Service {
public:
    bool Connect(const wchar_t* pipe)
    {
        // Lets the other side see who we are, but not act in our name.
        pipe_.reset(::CreateFileW(pipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                  SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
        return IsValid(pipe_);
    }

    // Null: the screen cannot be read. False when the service is gone or does not want any more colors.
    bool Send(const ScreenColors* colors)
    {
        std::string text;
        if (colors != nullptr) {
            for (const Rgb color : colors->cells) text += ToHex(color).substr(1);
        }
        const std::string message = DumpJson({{"id", 1}, {"method", "screen"}, {"params", {{"colors", text}}}});
        const auto length = static_cast<uint32_t>(message.size());
        std::string packet(sizeof(length), '\0');
        std::memcpy(packet.data(), &length, sizeof(length));
        packet += message;
        DWORD written = 0;
        if (!::WriteFile(pipe_.get(), packet.data(), static_cast<DWORD>(packet.size()), &written, nullptr)) return false;
        for (;;) {
            const auto answer = Receive();
            if (!answer) return false;
            const auto json = ParseJson(*answer);
            if (!json.is_object() || json.contains("event")) continue; // News for the app
            const auto result = json.find("result");
            return result != json.end() && result->is_object() && result->value("wanted", false);
        }
    }

private:
    std::optional<std::string> Receive()
    {
        uint32_t length = 0;
        if (!Read(&length, sizeof(length)) || length > 16 * 1024 * 1024) return std::nullopt;
        std::string text(length, '\0');
        return Read(text.data(), length) ? std::optional(std::move(text)) : std::nullopt;
    }
    bool Read(void* target, DWORD size)
    {
        for (DWORD done = 0; done < size;) {
            DWORD count = 0;
            if (!::ReadFile(pipe_.get(), static_cast<char*>(target) + done, size - done, &count, nullptr) || count == 0) return false;
            done += count;
        }
        return true;
    }

    UniqueHandle pipe_;
};

void SendColors(const wchar_t* pipe, HWND window, const std::atomic<bool>& stop)
{
    using Clock = std::chrono::steady_clock;
    Service service;
    ScreenReader reader;
    ScreenColors colors;
    bool readable = false;
    bool wanted = service.Connect(pipe) && service.Send(nullptr);
    if (wanted) ::PostMessageW(window, kConnected, 0, 0);
    auto sent = Clock::now();
    while (wanted && !stop) {
        const auto start = Clock::now();
        const ScreenReader::Result result = reader.Read(colors);
        if (result == ScreenReader::Result::New) readable = true;
        if (result == ScreenReader::Result::Failed) readable = false;
        if (result == ScreenReader::Result::New || Clock::now() - sent > kNews) {
            wanted = service.Send(readable ? &colors : nullptr);
            sent = Clock::now();
        }
        std::this_thread::sleep_until(start + (result == ScreenReader::Result::Failed ? Clock::duration(kRetry) : Clock::duration(kFrameTime)));
    }
    ::PostMessageW(window, WM_CLOSE, 0, 0);
}

void OpenApp()
{
    if (const HWND app = ::FindWindowW(L"WinUIDesktopWin32WindowClass", kTitle)) {
        if (::IsIconic(app)) ::ShowWindow(app, SW_RESTORE);
        ::SetForegroundWindow(app);
        return;
    }
    wchar_t own[MAX_PATH]{};
    ::GetModuleFileNameW(nullptr, own, MAX_PATH);
    const auto app = std::filesystem::path(own).parent_path().parent_path() / L"TidalPCARGB.Client" / L"TidalPCARGB.exe";
    ::ShellExecuteW(nullptr, L"open", app.c_str(), nullptr, app.parent_path().c_str(), SW_SHOWNORMAL);
}

NOTIFYICONDATAW TrayIcon(HWND window)
{
    NOTIFYICONDATAW icon{.cbSize = sizeof(icon), .hWnd = window, .uID = kTrayIcon,
                         .uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP, .uCallbackMessage = kTrayMessage};
    icon.hIcon = static_cast<HICON>(::LoadImageW(::GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                 ::GetSystemMetrics(SM_CXSMICON), ::GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    ::wcscpy_s(icon.szTip, L"TidalPCARGB: your lights follow the screen");
    return icon;
}

void ShowMenu(HWND window)
{
    const HMENU menu = ::CreatePopupMenu();
    ::AppendMenuW(menu, MF_STRING, kOpenApp, L"Open TidalPCARGB");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Only average colors are read. Nothing is saved or sent away.");
    ::AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"To stop, choose another effect in the app.");
    POINT mouse{};
    ::GetCursorPos(&mouse);
    ::SetForegroundWindow(window); // Otherwise the menu stays open after a click somewhere else.
    if (::TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, mouse.x, mouse.y, 0, window, nullptr) == kOpenApp) OpenApp();
    ::DestroyMenu(menu);
}

LRESULT CALLBACK OnMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    static const UINT taskbarCreated = ::RegisterWindowMessageW(L"TaskbarCreated"); // Explorer has started again.
    static bool connected = false;
    if (message == kConnected || (message == taskbarCreated && connected)) {
        connected = true;
        NOTIFYICONDATAW icon = TrayIcon(window);
        ::Shell_NotifyIconW(NIM_ADD, &icon);
        return 0;
    }
    if (message == kTrayMessage) {
        if (lParam == WM_LBUTTONUP) OpenApp();
        if (lParam == WM_RBUTTONUP) ShowMenu(window);
        return 0;
    }
    if (message == WM_DESTROY) {
        NOTIFYICONDATAW icon = TrayIcon(window);
        ::Shell_NotifyIconW(NIM_DELETE, &icon);
        ::PostQuitMessage(0);
        return 0;
    }
    return ::DefWindowProcW(window, message, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    if (__argc != 2) {
        ::MessageBoxW(nullptr, L"TidalPCARGB starts this program itself when your lights follow the screen.", kTitle, MB_ICONINFORMATION);
        return 2;
    }
    const std::wstring pipe = __wargv[1];
    // One is enough for each service.
    const UniqueHandle only(::CreateMutexW(nullptr, FALSE, (L"Local\\Screen." + pipe.substr(pipe.rfind(L'\\') + 1)).c_str()));
    if (!only || ::GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); // Needed for the newer way to read the screen.
    const WNDCLASSW type{.lpfnWndProc = OnMessage, .hInstance = instance, .lpszClassName = L"TidalPCARGB.Screen"};
    ::RegisterClassW(&type);
    const HWND window = ::CreateWindowExW(0, type.lpszClassName, kTitle, WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (window == nullptr) return 1;

    std::atomic<bool> stop = false;
    std::thread sender([&] { SendColors(pipe.c_str(), window, stop); });
    MSG message{};
    while (::GetMessageW(&message, nullptr, 0, 0) > 0) {
        ::TranslateMessage(&message);
        ::DispatchMessageW(&message);
    }
    stop = true;
    sender.join();
    return 0;
}
