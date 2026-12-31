#include "hal/AdlI2c.h"

#include "common/Log.h"
#include "common/Win32.h"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string_view>

namespace tidal {

namespace {

// Layouts from AMD's public ADL SDK.
constexpr int kAdlOk = 0;
constexpr int kAdlPathLength = 256;
constexpr int kActionRead = 1;
constexpr int kActionWrite = 2;
constexpr int kLineOem = 1;
constexpr int kSpeedKhz = 100;

struct AdlAdapterInfo {
    int size;
    int adapterIndex;
    char udid[kAdlPathLength];
    int busNumber;
    int deviceNumber;
    int functionNumber;
    int vendorId;
    char adapterName[kAdlPathLength];
    char displayName[kAdlPathLength];
    int present;
    int exist;
    char driverPath[kAdlPathLength];
    char driverPathExt[kAdlPathLength];
    char pnpString[kAdlPathLength];
    int osDisplayIndex;
};

struct AdlI2cRequest {
    int size;
    int line;
    int address;
    int offset;
    int action;
    int speed;
    int dataSize;
    char* data;
};

using AdlContext = void*;

void* __stdcall AdlAllocate(int size)
{
    return std::malloc(static_cast<size_t>(size));
}

// Reads the 4 hex digits that follow `key`, at an optional offset.
std::optional<uint16_t> HexField(std::string_view text, std::string_view key, size_t offset = 0)
{
    const size_t found = text.find(key);
    if (found == std::string_view::npos) return std::nullopt;
    const size_t start = found + key.size() + offset;
    if (start + 4 > text.size()) return std::nullopt;
    const std::string digits(text.substr(start, 4));
    char* end = nullptr;
    const unsigned long value = std::strtoul(digits.c_str(), &end, 16);
    if (end != digits.c_str() + 4) return std::nullopt;
    return static_cast<uint16_t>(value);
}

} // namespace

struct AdlLibrary::Functions {
    HMODULE module = nullptr;
    AdlContext context = nullptr;
    int (*create)(void*(__stdcall*)(int), int, AdlContext*) = nullptr;
    int (*destroy)(AdlContext) = nullptr;
    int (*adapterCount)(AdlContext, int*) = nullptr;
    int (*adapterInfo)(AdlContext, AdlAdapterInfo*, int) = nullptr;
    int (*i2c)(AdlContext, int, AdlI2cRequest*) = nullptr;

    ~Functions()
    {
        if (context != nullptr) destroy(context);
        if (module != nullptr) ::FreeLibrary(module);
    }
};

class AdlLibrary::Port final : public I2cPort {
public:
    Port(std::shared_ptr<AdlLibrary> library, int adapterIndex, uint8_t address)
        : library_(std::move(library)), adapterIndex_(adapterIndex), address_(address)
    {
    }

    bool Write(std::span<const uint8_t> data) override
    {
        std::vector<char> copy(data.begin(), data.end());
        return Run(kActionWrite, copy.data(), copy.size());
    }

    bool Read(std::span<uint8_t> data) override
    {
        return Run(kActionRead, reinterpret_cast<char*>(data.data()), data.size());
    }

private:
    bool Run(int action, char* data, size_t size)
    {
        AdlI2cRequest request{.size = sizeof(AdlI2cRequest),
                              .line = kLineOem,
                              .address = address_ << 1,
                              .offset = 0,
                              .action = action,
                              .speed = kSpeedKhz,
                              .dataSize = static_cast<int>(size),
                              .data = data};
        return library_->functions_->i2c(library_->functions_->context, adapterIndex_, &request) == kAdlOk;
    }

    std::shared_ptr<AdlLibrary> library_;
    int adapterIndex_;
    uint8_t address_;
};

AdlLibrary::AdlLibrary() : functions_(std::make_unique<Functions>()) {}
AdlLibrary::~AdlLibrary() = default;

std::shared_ptr<AdlLibrary> AdlLibrary::Load()
{
    std::shared_ptr<AdlLibrary> library(new AdlLibrary());
    Functions& f = *library->functions_;

    f.module = ::LoadLibraryExW(L"atiadlxx.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (f.module == nullptr) return nullptr;

    f.create = reinterpret_cast<decltype(f.create)>(::GetProcAddress(f.module, "ADL2_Main_Control_Create"));
    f.destroy = reinterpret_cast<decltype(f.destroy)>(::GetProcAddress(f.module, "ADL2_Main_Control_Destroy"));
    f.adapterCount =
        reinterpret_cast<decltype(f.adapterCount)>(::GetProcAddress(f.module, "ADL2_Adapter_NumberOfAdapters_Get"));
    f.adapterInfo =
        reinterpret_cast<decltype(f.adapterInfo)>(::GetProcAddress(f.module, "ADL2_Adapter_AdapterInfo_Get"));
    f.i2c = reinterpret_cast<decltype(f.i2c)>(::GetProcAddress(f.module, "ADL2_Display_WriteAndReadI2C"));
    if (!f.create || !f.destroy || !f.adapterCount || !f.adapterInfo || !f.i2c) return nullptr;

    if (f.create(AdlAllocate, 1, &f.context) != kAdlOk) {
        f.context = nullptr;
        LogWarning("The AMD driver library did not start");
        return nullptr;
    }
    return library;
}

std::vector<GpuInfo> AdlLibrary::Gpus() const
{
    int count = 0;
    if (functions_->adapterCount(functions_->context, &count) != kAdlOk || count <= 0) return {};

    std::vector<AdlAdapterInfo> adapters(static_cast<size_t>(count));
    const int bytes = static_cast<int>(adapters.size() * sizeof(AdlAdapterInfo));
    adapters[0].size = sizeof(AdlAdapterInfo);
    if (functions_->adapterInfo(functions_->context, adapters.data(), bytes) != kAdlOk) return {};

    // One card shows up once per display output. Keep the first of each bus.
    std::vector<GpuInfo> gpus;
    std::vector<int> seenBuses;
    for (const AdlAdapterInfo& adapter : adapters) {
        if (std::ranges::find(seenBuses, adapter.busNumber) != seenBuses.end()) continue;

        const std::string_view pnp(adapter.pnpString, ::strnlen(adapter.pnpString, kAdlPathLength));
        const auto vendor = HexField(pnp, "VEN_");
        const auto device = HexField(pnp, "DEV_");
        const auto subDevice = HexField(pnp, "SUBSYS_");
        const auto subVendor = HexField(pnp, "SUBSYS_", 4);
        if (!vendor || !device || !subDevice || !subVendor) continue;

        seenBuses.push_back(adapter.busNumber);
        gpus.push_back({.adapterIndex = adapter.adapterIndex,
                        .vendorId = *vendor,
                        .deviceId = *device,
                        .subVendorId = *subVendor,
                        .subDeviceId = *subDevice,
                        .name = std::string(adapter.adapterName, ::strnlen(adapter.adapterName, kAdlPathLength))});
    }
    return gpus;
}

std::unique_ptr<I2cPort> AdlLibrary::OpenPort(int adapterIndex, uint8_t address)
{
    if (!IsAllowedAddress(address)) return nullptr;
    return std::make_unique<Port>(shared_from_this(), adapterIndex, address);
}

} // namespace tidal
