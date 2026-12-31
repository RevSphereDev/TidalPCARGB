#pragma once
#include "devices/DeviceModels.h"
#include "devices/EneMemory.h"
#include "devices/LightingDevice.h"
#include "hal/SystemInfo.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace tidal {

class AdlLibrary;

// A device that is connected and has a driver, but is not opened yet.
struct DeviceCandidate {
    std::string id;
    std::string name;
    DeviceKind kind = DeviceKind::Other;
    Trust trust;
    bool askFirst = true; // While it is experimental, the user must turn it on before anything is sent to it.
    std::function<std::unique_ptr<LightingDevice>()> open;
};

// A device that is there but cannot be controlled, with the reason. Shown in the device list, so
// that nobody has to wonder why it is missing.
struct OtherDevice {
    std::string name;
    DeviceKind kind = DeviceKind::Other;
    std::string title;   // "This mouse has no RGB lighting"
    std::string message;
    std::string action;  // What the client can offer: "enable-memory", "turn-on" or empty
    std::string id;      // For "turn-on"

    friend bool operator==(const OtherDevice&, const OtherDevice&) = default;
};

struct ScanResult {
    std::vector<DeviceCandidate> candidates;
    std::vector<OtherDevice> unlit;
};

// Other RGB programs that are running and may fight over the same lights.
std::vector<std::string> RunningRivals();

// Finds the supported devices of this PC. New drivers are added in Scan(), new models in the folder "devices".
class DeviceCatalog {
public:
    explicit DeviceCatalog(DeviceModels models = {});

    // With `memoryEnabled` off, the SMBus is not touched at all.
    ScanResult Scan(bool memoryEnabled);

    // Why the RGB memory of this PC cannot be controlled right now. Empty when it has none.
    std::optional<OtherDevice> MemoryProblem(bool memoryEnabled) const;

    const SystemInfo& System() const { return system_; }

    // Empty when no stick has lights that this program can control.
    std::optional<RgbMemory> SupportedMemory() const;

private:
    void ScanHid(ScanResult& result) const;
    void ScanGpus(ScanResult& result);

    DeviceModels models_;
    SystemInfo system_;
    std::shared_ptr<AdlLibrary> adl_;
    bool adlTried_ = false;
};

} // namespace tidal
