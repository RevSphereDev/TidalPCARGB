#include "engine/DeviceManager.h"

#include "common/Log.h"
#include "devices/EneMemory.h"

#include <hidsdi.h>
#include <powrprof.h>

#include <algorithm>
#include <format>
#include <map>

#pragma comment(lib, "powrprof.lib")

namespace tidal {

namespace {

constexpr DWORD kSettleMs = 750;  // One device plugs in as several interfaces, so wait for the rest.
constexpr DWORD kRetryMs = 5000;
constexpr int kMaxRetries = 12;
constexpr const char* kTurnOn = "turn-on";

// Whether the user wants this device to be lit. A device that was used before stays on, whatever its status is now.
bool IsWanted(const DeviceCandidate& device, const Settings& settings)
{
    if (!device.askFirst || IsConfirmed(device.kind, device.trust)) return true;
    const auto saved = settings.devices.find(device.id);
    return saved != settings.devices.end() && saved->second.enabled;
}

OtherDevice Waiting(const DeviceCandidate& device)
{
    std::string tested = "Nobody has tested it on this model yet.";
    if (!device.trust.problem.empty()) {
        tested = "A user reported a problem: " + device.trust.problem;
    } else if (device.trust.confirmedBy > 0) {
        tested = std::format("So far it works for {} user{}.", device.trust.confirmedBy,
                             device.trust.confirmedBy == 1 ? "" : "s");
    }
    return {.name = device.name,
            .kind = device.kind,
            .title = "Support for this device is experimental",
            .message = tested + " TidalPCARGB sends nothing to it until you turn it on.",
            .action = kTurnOn,
            .id = device.id};
}

} // namespace

bool ApplyScan(LightingEngine& engine, const ScanResult& found,
               const std::function<void(std::vector<OtherDevice>)>& showOthers)
{
    const Settings settings = engine.CurrentSettings();
    std::vector<OtherDevice> others;
    std::map<std::string, const DeviceCandidate*> wanted;
    for (const DeviceCandidate& device : found.candidates) {
        if (IsWanted(device, settings)) {
            wanted[device.id] = &device;
        } else {
            others.push_back(Waiting(device));
        }
    }
    others.insert(others.end(), found.unlit.begin(), found.unlit.end());
    showOthers(others);

    for (const std::string& id : engine.LostDevices()) engine.RemoveDevice(id);
    for (const std::string& id : engine.DeviceIds()) {
        if (wanted.erase(id) == 0) engine.RemoveDevice(id);
    }

    bool complete = true;
    for (const auto& [id, candidate] : wanted) {
        if (auto device = candidate->open()) {
            engine.AddDevice(std::move(device), candidate->trust);
            continue;
        }
        complete = false;
        if (candidate->kind == DeviceKind::Memory) continue; // MemoryProblem() explains this one.
        others.push_back({.name = candidate->name,
                          .kind = candidate->kind,
                          .title = "This device does not answer",
                          .message = "TidalPCARGB tries again a few times. If it stays like this, restart the PC. The "
                                     "log file has details.",
                          .id = id});
    }
    if (!complete) showOthers(others);
    return complete;
}

DeviceManager::DeviceManager(LightingEngine& engine, DeviceCatalog catalog, std::function<void()> othersChanged)
    : engine_(engine), catalog_(std::move(catalog)), othersChanged_(std::move(othersChanged))
{
}

DeviceManager::~DeviceManager()
{
    // Both wait for a callback that is still running, so nothing touches this object afterwards.
    if (usbNotification_ != nullptr) ::CM_Unregister_Notification(usbNotification_);
    if (powerNotification_ != nullptr) ::PowerUnregisterSuspendResumeNotification(powerNotification_);
    ::SetEvent(stop_.get());
    if (thread_.joinable()) thread_.join();
}

void DeviceManager::Start()
{
    CM_NOTIFY_FILTER filter{.cbSize = sizeof(CM_NOTIFY_FILTER), .FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE};
    ::HidD_GetHidGuid(&filter.u.DeviceInterface.ClassGuid);
    if (::CM_Register_Notification(&filter, this, OnUsbChange, &usbNotification_) != CR_SUCCESS) {
        LogWarning("Windows will not tell us about devices being plugged in");
    }

    DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS power{.Callback = OnPowerChange, .Context = this};
    if (::PowerRegisterSuspendResumeNotification(DEVICE_NOTIFY_CALLBACK, &power, &powerNotification_) !=
        ERROR_SUCCESS) {
        LogWarning("Windows will not tell us about sleep and wake");
    }

    thread_ = std::thread([this] { Run(); });
}

DWORD CALLBACK DeviceManager::OnUsbChange(HCMNOTIFICATION, void* context, CM_NOTIFY_ACTION action,
                                          PCM_NOTIFY_EVENT_DATA, DWORD)
{
    if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL || action == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL) {
        static_cast<DeviceManager*>(context)->RequestScan();
    }
    return ERROR_SUCCESS;
}

ULONG CALLBACK DeviceManager::OnPowerChange(void* context, ULONG type, void*)
{
    if (type == PBT_APMRESUMEAUTOMATIC) {
        // Sleep cuts the power: memory sticks are back on their shared address and USB devices
        // run their own effects again.
        auto* self = static_cast<DeviceManager*>(context);
        self->reopenAll_ = true;
        self->RequestScan();
    }
    return ERROR_SUCCESS;
}

void DeviceManager::RequestScan()
{
    ::SetEvent(scan_.get());
}

std::vector<OtherDevice> DeviceManager::Others() const
{
    std::vector<OtherDevice> others;
    const std::vector<std::string> open = engine_.DeviceIds();
    if (std::ranges::find(open, kMemoryDeviceId) == open.end()) {
        if (auto problem = catalog_.MemoryProblem(engine_.CurrentSettings().memoryEnabled)) {
            others.push_back(std::move(*problem));
        }
    }
    const std::scoped_lock lock(mutex_);
    others.insert(others.end(), others_.begin(), others_.end());
    return others;
}

bool DeviceManager::TurnOn(std::string_view id)
{
    {
        const std::scoped_lock lock(mutex_);
        const bool waits = std::ranges::any_of(
            others_, [&](const OtherDevice& device) { return device.action == kTurnOn && device.id == id; });
        if (!waits) return false;
    }
    LogInfo("The user turned on the experimental device {}", id);
    engine_.EnableNewDevice(id);
    RequestScan();
    return true;
}

std::vector<std::string> DeviceManager::Rivals() const
{
    return RunningRivals();
}

void DeviceManager::Run()
{
    int retries = 0;
    bool complete = Scan();

    const HANDLE handles[]{stop_.get(), scan_.get()};
    for (;;) {
        const bool retry = (!complete || !engine_.LostDevices().empty()) && retries < kMaxRetries;
        const DWORD wait = ::WaitForMultipleObjects(2, handles, FALSE, retry ? kRetryMs : INFINITE);
        if (wait == WAIT_OBJECT_0) return;
        if (wait == WAIT_OBJECT_0 + 1) {
            if (::WaitForSingleObject(stop_.get(), kSettleMs) == WAIT_OBJECT_0) return;
            ::ResetEvent(scan_.get()); // The rest of the same change is covered by this scan.
            retries = 0;
        } else {
            ++retries;
        }

        if (reopenAll_.exchange(false)) {
            LogInfo("The PC woke up. Opening all devices again");
            for (const std::string& id : engine_.DeviceIds()) engine_.RemoveDevice(id);
        }
        complete = Scan();
    }
}

bool DeviceManager::Scan()
{
    const ScanResult found = catalog_.Scan(engine_.CurrentSettings().memoryEnabled);
    return ApplyScan(engine_, found, [this](std::vector<OtherDevice> others) {
        {
            const std::scoped_lock lock(mutex_);
            if (others == others_) return;
            others_ = std::move(others);
        }
        othersChanged_();
    });
}

} // namespace tidal
