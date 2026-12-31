#include "App.h"
#include "ProtectedFolder.h"
#include "ServiceHost.h"
#include "common/Log.h"
#include "common/Win32.h"
#include "devices/DeviceCatalog.h"
#include "devices/EneMemory.h"
#include "engine/SystemSignals.h"
#include "hal/GigabyteSmBus.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

using namespace tidal;

namespace {

HANDLE g_stop = nullptr;
HANDLE g_finished = nullptr;

BOOL WINAPI OnConsoleEvent(DWORD type)
{
    ::SetEvent(g_stop);
    // Closing the window ends the program as soon as this returns, so give the lights back first.
    if (type != CTRL_C_EVENT && type != CTRL_BREAK_EVENT) ::WaitForSingleObject(g_finished, 4000);
    return TRUE;
}

int RunInConsole(int seconds)
{
    g_stop = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_finished = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ::SetConsoleCtrlHandler(OnConsoleEvent, TRUE);

    const std::filesystem::path folder = UserDataFolder();
    InitLog(folder / L"service.log", /*echo*/ true);

    App app(folder, [] { ::SetEvent(g_stop); });
    std::string error;
    if (!app.Start(error)) return 1;
    std::puts("Press Ctrl+C to stop.");
    ::WaitForSingleObject(g_stop, seconds > 0 ? static_cast<DWORD>(seconds) * 1000 : INFINITE);
    app.Stop();
    ::SetEvent(g_finished);
    return 0;
}

// Does not change any light and does not touch the memory. With `open`, the devices are asked to describe
// themselves. Without it, nothing is sent to those that are experimental.
int ListDevices(bool open)
{
    InitLog({}, /*echo*/ true); // It names device files with a mistake.
    DeviceCatalog catalog(DeviceModels::Load(ProgramFolder() / L"devices"));
    std::printf("Motherboard: %s, %s\n", catalog.System().boardVendor.c_str(), catalog.System().boardName.c_str());
    for (const MemoryModule& module : catalog.System().memory) {
        std::printf("Memory:      %s, %s%s\n", module.slot.c_str(), module.partNumber.c_str(),
                    ene::IsSupportedModule(module.partNumber) ? " (RGB, supported)" : "");
    }
    std::puts("");

    ScanResult result = catalog.Scan(/*memoryEnabled*/ false);
    for (const DeviceCandidate& candidate : result.candidates) {
        const bool confirmed = IsConfirmed(candidate.kind, candidate.trust);
        std::printf("[%s, works for %d user(s)] ", confirmed ? "confirmed" : "experimental", candidate.trust.confirmedBy);
        if (!open && !confirmed) {
            std::printf("%s\n  %s\n\n", candidate.name.c_str(), candidate.id.c_str());
            continue;
        }
        const auto device = candidate.open();
        if (!device) {
            std::printf("%s: did not open\n\n", candidate.id.c_str());
            continue;
        }
        const DeviceInfo& info = device->Info();
        std::printf("%s\n  %s, %s, up to %d frames per second\n", info.name.c_str(), info.connection.c_str(),
                    info.details.c_str(), info.framesPerSecond);
        for (const ZoneInfo& zone : info.zones) {
            std::printf("  - %s: %zu LED%s\n", zone.name.c_str(), zone.leds.size(), zone.leds.size() == 1 ? "" : "s");
        }
        std::puts("");
    }
    std::vector<OtherDevice> others = result.unlit;
    if (auto problem = catalog.MemoryProblem(/*memoryEnabled*/ false)) others.push_back(std::move(*problem));
    for (const OtherDevice& device : others) {
        std::printf("%s\n  %s. %s\n\n", device.name.c_str(), device.title.c_str(), device.message.c_str());
    }
    for (const std::string& rival : RunningRivals()) std::printf("Also running: %s\n", rival.c_str());
    return 0;
}

// Looks for RGB memory. Changes nothing: no colors, no addresses.
int ProbeMemory()
{
    DeviceCatalog catalog;
    const std::optional<RgbMemory> memory = catalog.SupportedMemory();
    if (!memory) {
        std::puts("This PC has no supported RGB memory.");
        return 1;
    }
    if (FindGigabyteBoard(catalog.System().boardName) == nullptr) {
        std::printf("The BIOS functions of this motherboard are not known yet: %s\n", catalog.System().boardName.c_str());
        return 1;
    }
    std::string error;
    const auto bus = GigabyteSmBus::Open(error);
    if (!bus) {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    for (int i = 0; i < 256; ++i) {
        const auto address = static_cast<uint8_t>(i);
        if (!SmBus::IsAllowedAddress(address)) continue;
        const SmBusLock lock(*bus);
        const auto start = std::chrono::steady_clock::now();
        const bool answers = bus->Ping(address);
        const std::chrono::duration<double, std::milli> time = std::chrono::steady_clock::now() - start;
        std::printf("Address 0x%02X, %.2f ms: ", address, time.count());
        if (!answers) {
            std::puts("empty");
        } else if (ene::IsController(*bus, address)) {
            std::printf("RGB controller %s%s\n", ene::ReadVersion(*bus, address).c_str(),
                        address == ene::kSharedAddress ? ", waiting for an address of its own" : "");
        } else {
            std::puts("another chip");
        }
    }
    const auto start = std::chrono::steady_clock::now();
    const auto sticks = ene::FindSticks(*bus, memory->sticks);
    const std::chrono::duration<double, std::milli> time = std::chrono::steady_clock::now() - start;
    for (const ene::Stick& stick : sticks) {
        std::printf("Memory stick at 0x%02X: slot %d, %s, %zu LEDs\n", stick.address, stick.slot, stick.version.c_str(), stick.leds);
    }
    std::printf("%zu supported stick(s) with an address of their own, found in %.0f ms\n", sticks.size(), time.count());
    return 0;
}

// Measures everything that lights can follow, and shows it once per second. Changes nothing.
int ProbeSignals(int seconds)
{
    InitLog({}, /*echo*/ true); // It says which sensors and which sound output are used.
    SystemSignals signals({});
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds > 0 ? seconds : 10);
    while (std::chrono::steady_clock::now() < end) {
        double bass = 0; // The highest in this second. The other levels are from its end.
        for (int i = 0; i < 50; ++i) {
            bass = std::max(bass, signals.Sound().bass);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        for (const SensorInfo& sensor : signals.Sensors()) signals.Temperature(sensor.id);
        for (const auto& [id, temperature] : signals.Readings().temperatures) std::printf("%s %.1f C  ", id.c_str(), temperature);

        const SoundLevels sound = signals.Sound();
        std::printf("| loudness %3.0f%%, bass %3.0f%%, tones ", 100 * sound.loudness, 100 * bass);
        for (const double tone : sound.tones) std::putchar(" .:-=+*#%@"[static_cast<int>(tone * 9.99)]);
        std::puts("");
        std::fflush(stdout);
    }
    return 0;
}

int Finish(bool success, const char* message, const std::string& error)
{
    std::puts(success ? message : error.c_str());
    return success ? 0 : 1;
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    ::SetConsoleOutputCP(CP_UTF8);
    const std::wstring_view command = argc > 1 ? argv[1] : L"";
    std::string error;

    if (command.empty()) {
        if (RunAsService()) return 0;
        // Started by hand, so explain what is possible.
    } else if (command == L"--console") {
        return RunInConsole(argc > 2 ? ::_wtoi(argv[2]) : 0);
    } else if (command == L"--list") {
        return ListDevices(argc > 2 && std::wstring_view(argv[2]) == L"open");
    } else if (command == L"--probe-memory") {
        return ProbeMemory();
    } else if (command == L"--probe-signals") {
        return ProbeSignals(argc > 2 ? ::_wtoi(argv[2]) : 0);
    } else if (command == L"--install") {
        const bool success = InstallService(error);
        return Finish(success, "The service is installed and running.", error);
    } else if (command == L"--uninstall") {
        const bool success = UninstallService(error);
        return Finish(success, "The service is removed.", error);
    }

    std::printf("TidalPCARGB %s controls the RGB lighting of this PC.\n\n"
                "  --console [seconds]  Run in this window instead of as a service\n"
                "  --list [open]        Show the devices, without changing any light. With \"open\", also asks\n"
                "                       experimental devices for their details\n"
                "  --probe-memory       Look for RGB memory, without changing anything (administrator)\n"
                "  --probe-signals [seconds]\n"
                "                       Show the temperatures and the levels of the music (CPU: administrator)\n"
                "  --install            Install and start the Windows service (administrator)\n"
                "  --uninstall          Stop and remove the Windows service (administrator)\n",
                kAppVersion);
    return command.empty() ? 0 : 2;
}
