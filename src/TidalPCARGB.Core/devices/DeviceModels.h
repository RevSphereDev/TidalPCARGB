#pragma once
#include "devices/GigabyteGpu.h"
#include "devices/Ite8297.h"
#include "devices/LightingDevice.h"

#include <deque>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace tidal {

// One device model, read from a JSON file in the folder "devices". See the README there.
struct DeviceModel {
    enum class Driver { None, Ite8297, AsusKeyboard, GigabyteGpu };

    Driver driver = Driver::None;
    std::string name;
    DeviceKind kind = DeviceKind::Other;
    Trust trust;

    // How it is recognized. Which of these is used depends on the driver.
    uint16_t usbVendor = 0;
    uint16_t usbProduct = 0;
    std::string board;

    std::vector<ite8297::OnboardZone> zones;
    gigabytegpu::Model gpu;

    // Why it cannot be lit, for Driver::None.
    std::string title;
    std::string message;
};

// All known device models.
class DeviceModels {
public:
    // Reads all *.json files of a folder. One with a mistake is skipped and named in the log.
    static DeviceModels Load(const std::filesystem::path& folder);

    // Adds a model from the text of its file. Returns what is wrong with it, or an empty text.
    std::string Add(std::string_view text);

    size_t Count() const { return models_.size(); }

    // These return null for an unknown device.
    const DeviceModel* FindUsb(uint16_t vendorId, uint16_t productId) const;
    const DeviceModel* FindBoard(std::string_view name) const;
    const DeviceModel* FindGpu(const GpuInfo& gpu) const; // Only with the same four PCI IDs

private:
    std::deque<DeviceModel> models_; // Keeps its addresses when it grows
};

} // namespace tidal
