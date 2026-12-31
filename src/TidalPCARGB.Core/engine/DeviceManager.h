#pragma once
#include "common/Win32.h"
#include "devices/DeviceCatalog.h"
#include "engine/LightingEngine.h"

#include <windows.h>

#include <cfgmgr32.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace tidal {

// The part of the device manager that clients can reach. An interface, so the API can be tested alone.
class DeviceDirectory {
public:
    virtual ~DeviceDirectory() = default;
    virtual std::vector<OtherDevice> Others() const = 0;
    virtual std::vector<std::string> Rivals() const = 0;
    virtual void RequestScan() = 0; // Returns at once. The scan runs in the background.

    // Starts to use one of the Others() that waits for the user. False when there is no such device.
    virtual bool TurnOn(std::string_view id) = 0;
};

// Opens and closes devices, so that the engine has those that were found. An experimental device is left
// alone until the user turns it on. `showOthers` gets the devices without lights, before anything is closed
// and again when some did not open. Returns false in that case.
bool ApplyScan(LightingEngine& engine, const ScanResult& found,
               const std::function<void(std::vector<OtherDevice>)>& showOthers);

// Opens devices and hands them to the engine: at start, when something is plugged in, when a
// device stops responding, and after the PC wakes up.
class DeviceManager final : public DeviceDirectory {
public:
    // `othersChanged` is called when Others() has something new.
    DeviceManager(LightingEngine& engine, DeviceCatalog catalog, std::function<void()> othersChanged);
    ~DeviceManager() override;
    DeviceManager(const DeviceManager&) = delete;
    DeviceManager& operator=(const DeviceManager&) = delete;

    void Start();

    std::vector<OtherDevice> Others() const override;
    std::vector<std::string> Rivals() const override;
    void RequestScan() override;
    bool TurnOn(std::string_view id) override;

private:
    static DWORD CALLBACK OnUsbChange(HCMNOTIFICATION, void* context, CM_NOTIFY_ACTION action, PCM_NOTIFY_EVENT_DATA,
                                      DWORD);
    static ULONG CALLBACK OnPowerChange(void* context, ULONG type, void*);

    void Run();
    bool Scan(); // False when a device is there but could not be opened.

    LightingEngine& engine_;
    DeviceCatalog catalog_;
    const std::function<void()> othersChanged_;

    UniqueHandle stop_{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    UniqueHandle scan_{::CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::atomic<bool> reopenAll_ = false;
    HCMNOTIFICATION usbNotification_ = nullptr;
    HPOWERNOTIFY powerNotification_ = nullptr;
    std::thread thread_;

    mutable std::mutex mutex_;
    std::vector<OtherDevice> others_; // Guarded by mutex_
};

} // namespace tidal
