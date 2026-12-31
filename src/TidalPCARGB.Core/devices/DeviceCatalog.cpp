#include "devices/DeviceCatalog.h"

#include "common/Log.h"
#include "common/Win32.h"
#include "devices/AsusKeyboard.h"
#include "devices/EneMemory.h"
#include "devices/GigabyteGpu.h"
#include "devices/HidLampArray.h"
#include "devices/Ite8297.h"
#include "hal/AdlI2c.h"
#include "hal/GigabyteSmBus.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <set>

namespace tidal {

namespace {

struct RivalProgram {
    std::string_view process;
    const char* name;
};

constexpr RivalProgram kRivals[]{
    {"armourycrate.service.exe", "Armoury Crate"}, {"lightingservice.exe", "ASUS AURA"},
    {"rgbfusion.exe", "RGB Fusion"},               {"gcc.exe", "Gigabyte Control Center"},
    {"openrgb.exe", "OpenRGB"},                    {"signalrgb.exe", "SignalRGB"},
    {"icue.exe", "Corsair iCUE"},
};

std::string Lower(std::string text)
{
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::unique_ptr<HidLampArray> OpenLampArray(const HidInfo& hid, const std::string& id)
{
    auto port = HidDevice::Open(hid.path);
    if (!port) return nullptr;
    std::string name = port->ProductName();
    if (name.empty()) name = "Dynamic Lighting device";
    const auto fields = port->FeatureFields();
    return HidLampArray::Create(std::move(port), hid, fields, id, name);
}

std::unique_ptr<AsusKeyboard> OpenAsusKeyboard(const HidInfo& lampArray, const std::wstring& commandPath,
                                               const std::string& id)
{
    auto lamps = OpenLampArray(lampArray, id);
    auto port = HidCommandDevice::Open(commandPath);
    return lamps && port ? AsusKeyboard::Create(std::move(port), std::move(lamps)) : nullptr;
}

// Where the ASUS keyboard number `copy` (1 for the first of its model) takes commands.
std::wstring FindAsusCommands(const std::vector<HidInfo>& all, const HidInfo& keyboard, int copy)
{
    for (const HidInfo& hid : all) {
        const bool matches = hid.vendorId == keyboard.vendorId && hid.productId == keyboard.productId &&
                             hid.usagePage == asuskeyboard::kUsagePage && hid.outputLength == asuskeyboard::kReportSize;
        if (matches && --copy == 0) return hid.path;
    }
    return {};
}

} // namespace

DeviceCatalog::DeviceCatalog(DeviceModels models) : models_(std::move(models)), system_(ReadSystemInfo())
{
}

std::optional<RgbMemory> DeviceCatalog::SupportedMemory() const
{
    RgbMemory memory;
    for (const MemoryModule& module : system_.memory) {
        if (!ene::IsSupportedModule(module.partNumber)) continue;
        if (memory.sticks++ == 0) memory.partNumber = module.partNumber;
    }
    if (memory.sticks == 0) return std::nullopt;
    if (const GigabyteBoard* board = FindGigabyteBoard(system_.boardName)) {
        memory.slots.assign(board->memorySlots.begin(), board->memorySlots.end());
    }
    return memory;
}

ScanResult DeviceCatalog::Scan(bool memoryEnabled)
{
    ScanResult result;
    ScanHid(result);
    ScanGpus(result);

    const std::optional<RgbMemory> memory = SupportedMemory();
    if (memoryEnabled && memory && FindGigabyteBoard(system_.boardName) != nullptr && IsElevated()) {
        result.candidates.push_back(
            {.id = kMemoryDeviceId,
             .name = "G.Skill Trident Z RGB",
             .kind = DeviceKind::Memory,
             .trust = {.confirmedBy = 1},
             .askFirst = false, // The memory has a switch of its own.
             .open = [memory = *memory]() -> std::unique_ptr<LightingDevice> {
                 std::string error;
                 auto bus = GigabyteSmBus::Open(error);
                 if (!bus) {
                     LogWarning("Memory lighting is not available: {}", error);
                     return nullptr;
                 }
                 return EneMemory::Create(std::move(bus), memory);
             }});
    }
    return result;
}

void DeviceCatalog::ScanHid(ScanResult& result) const
{
    std::map<std::string, int> copies;
    std::set<const DeviceModel*> unlitSeen;

    const std::vector<HidInfo> all = EnumerateHid();
    for (const HidInfo& hid : all) {
        if (hid.vendorId == ite8297::kVendorId && hid.productId == ite8297::kProductId &&
            hid.usagePage == ite8297::kUsagePage && hid.usage == ite8297::kUsage) {
            const DeviceModel* board = models_.FindBoard(system_.boardName);
            DeviceCandidate candidate{.id = "usb-048d-8297",
                                      .name = board != nullptr ? board->name : system_.boardName,
                                      .kind = DeviceKind::Motherboard};
            if (board != nullptr) candidate.trust = board->trust;
            candidate.open = [hid, name = candidate.name, zones = board != nullptr ? board->zones : std::vector<ite8297::OnboardZone>{}]()
                -> std::unique_ptr<LightingDevice> {
                auto port = HidDevice::Open(hid.path);
                return port ? Ite8297Motherboard::Create(std::move(port), name, zones) : nullptr;
            };
            result.candidates.push_back(std::move(candidate));
            continue;
        }

        const DeviceModel* model = models_.FindUsb(hid.vendorId, hid.productId);
        if (model != nullptr && model->driver == DeviceModel::Driver::None) {
            if (unlitSeen.insert(model).second) {
                result.unlit.push_back(
                    {.name = model->name, .kind = model->kind, .title = model->title, .message = model->message});
            }
            continue;
        }

        if (hid.usagePage == lamparray::kUsagePage && hid.usage == lamparray::kUsage) {
            // Two identical keyboards get different IDs.
            std::string id = std::format("usb-{:04x}-{:04x}", hid.vendorId, hid.productId);
            const int copy = ++copies[id];
            if (copy > 1) id += std::format("-{}", copy);

            if (model != nullptr) {
                result.candidates.push_back({.id = id,
                                             .name = model->name,
                                             .kind = model->kind,
                                             .trust = model->trust,
                                             .open = [hid, id, path = FindAsusCommands(all, hid, copy)] {
                                                 return OpenAsusKeyboard(hid, path, id);
                                             }});
            } else {
                result.candidates.push_back(
                    {.id = id,
                     .name = std::format("Dynamic Lighting device {:04X}:{:04X}", hid.vendorId, hid.productId),
                     .open = [hid, id] { return OpenLampArray(hid, id); }});
            }
            continue;
        }
    }
}

void DeviceCatalog::ScanGpus(ScanResult& result)
{
    if (!adlTried_) {
        adlTried_ = true;
        adl_ = AdlLibrary::Load();
    }
    if (!adl_) return;

    for (const GpuInfo& gpu : adl_->Gpus()) {
        const DeviceModel* model = models_.FindGpu(gpu);
        if (model == nullptr) continue;
        const std::string id = std::format("pci-{:04x}-{:04x}-{:04x}-{:04x}", gpu.vendorId, gpu.deviceId,
                                           gpu.subVendorId, gpu.subDeviceId);
        result.candidates.push_back(
            {.id = id,
             .name = model->name,
             .kind = model->kind,
             .trust = model->trust,
             .open = [adl = adl_, index = gpu.adapterIndex, model = model->gpu, id]() -> std::unique_ptr<LightingDevice> {
                 auto port = adl->OpenPort(index, model.address);
                 return port ? GigabyteGpu::Create(std::move(port), model, id) : nullptr;
             }});
    }
}

std::optional<OtherDevice> DeviceCatalog::MemoryProblem(bool memoryEnabled) const
{
    if (!SupportedMemory()) return std::nullopt;

    OtherDevice problem{.name = "G.Skill Trident Z RGB", .kind = DeviceKind::Memory};
    if (FindGigabyteBoard(system_.boardName) == nullptr) {
        problem.title = "Memory lighting does not work on this motherboard yet";
        problem.message = "TidalPCARGB reaches the lights of memory sticks through the BIOS of the motherboard. So far "
                          "it only knows how to do that on the Gigabyte X570 AORUS PRO WIFI.";
    } else if (!memoryEnabled) {
        problem.title = "Memory lighting is off";
        problem.message = "It is new, and it stays off until you turn it on. TidalPCARGB only talks to the LED "
                          "controllers and never to the chips that hold the memory settings.";
        problem.action = "enable-memory";
    } else if (!IsElevated()) {
        problem.title = "Memory lighting needs the Windows service";
        problem.message = "Right now TidalPCARGB runs as a normal program, without the rights to reach the memory "
                          "sticks. Install it as a Windows service.";
    } else {
        problem.title = "The memory lights did not answer";
        problem.message = "No supported LED controller was found on the memory sticks. The log file has details.";
    }
    return problem;
}

std::vector<std::string> RunningRivals()
{
    std::set<std::string> rivals;
    for (const std::string& process : RunningProcesses()) {
        const std::string name = Lower(process);
        for (const RivalProgram& rival : kRivals) {
            if (name == rival.process) rivals.insert(rival.name);
        }
    }
    return {rivals.begin(), rivals.end()};
}

} // namespace tidal
