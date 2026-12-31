#include "hal/WindowsSensors.h"

#include <winternl.h> // For d3dkmthk.h

#include <d3dkmthk.h>
#include <winioctl.h>

#include <array>
#include <cstddef>
#include <format>

#pragma comment(lib, "gdi32.lib")

namespace tidal {

namespace {

constexpr double kHighestTemperature = 150; // Anything above is an error, not a temperature.

std::optional<double> Checked(double temperature)
{
    if (temperature <= 0 || temperature > kHighestTemperature) return std::nullopt;
    return temperature;
}

// Closes the handle that Windows opened for us.
class OpenAdapter {
public:
    explicit OpenAdapter(D3DKMT_HANDLE handle) : handle_(handle) {}
    ~OpenAdapter()
    {
        const D3DKMT_CLOSEADAPTER close{.hAdapter = handle_};
        ::D3DKMTCloseAdapter(&close);
    }
    OpenAdapter(const OpenAdapter&) = delete;
    OpenAdapter& operator=(const OpenAdapter&) = delete;

    D3DKMT_HANDLE get() const { return handle_; }

private:
    D3DKMT_HANDLE handle_;
};

template <class T>
bool Query(D3DKMT_HANDLE adapter, KMTQUERYADAPTERINFOTYPE type, T& data)
{
    const D3DKMT_QUERYADAPTERINFO query{
        .hAdapter = adapter, .Type = type, .pPrivateDriverData = &data, .PrivateDriverDataSize = sizeof(data)};
    return NT_SUCCESS(::D3DKMTQueryAdapterInfo(&query));
}

std::optional<double> ReadAdapter(D3DKMT_HANDLE adapter)
{
    D3DKMT_ADAPTER_PERFDATA data{}; // What the Task Manager shows too.
    if (!Query(adapter, KMTQAITYPE_ADAPTERPERFDATA, data)) return std::nullopt;
    return Checked(data.Temperature / 10.0);
}

template <class T>
bool Query(HANDLE drive, STORAGE_PROPERTY_ID property, T& data)
{
    STORAGE_PROPERTY_QUERY query{.PropertyId = property, .QueryType = PropertyStandardQuery};
    DWORD size = 0;
    return ::DeviceIoControl(drive, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &data, sizeof(data), &size,
                             nullptr) != FALSE;
}

// Access 0 is enough for questions about the drive, and needs no administrator rights.
UniqueHandle OpenDrive(const std::wstring& path)
{
    return UniqueHandle(
        ::CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
}

std::string Trim(std::string text)
{
    const size_t first = text.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(' ') - first + 1);
}

} // namespace

std::vector<GraphicsAdapter> FindGraphicsAdapters()
{
    D3DKMT_ENUMADAPTERS2 all{};
    if (!NT_SUCCESS(::D3DKMTEnumAdapters2(&all)) || all.NumAdapters == 0) return {};
    std::vector<D3DKMT_ADAPTERINFO> infos(all.NumAdapters);
    all.pAdapters = infos.data();
    if (!NT_SUCCESS(::D3DKMTEnumAdapters2(&all))) return {};

    std::vector<GraphicsAdapter> found;
    for (ULONG i = 0; i < all.NumAdapters; ++i) {
        const OpenAdapter adapter(infos[i].hAdapter);
        if (!ReadAdapter(adapter.get())) continue; // For example the one that Windows draws with when there is no card.
        D3DKMT_ADAPTERREGISTRYINFO names{};
        const bool named = Query(adapter.get(), KMTQAITYPE_ADAPTERREGISTRYINFO, names);
        found.push_back({.id = infos[i].AdapterLuid, .name = named ? Narrow(names.AdapterString) : std::string()});
    }
    return found;
}

std::optional<double> ReadTemperature(const GraphicsAdapter& adapter)
{
    D3DKMT_OPENADAPTERFROMLUID open{.AdapterLuid = adapter.id};
    if (!NT_SUCCESS(::D3DKMTOpenAdapterFromLuid(&open))) return std::nullopt;
    const OpenAdapter opened(open.hAdapter);
    return ReadAdapter(opened.get());
}

std::vector<NvmeDrive> FindNvmeDrives()
{
    constexpr int kMostDrives = 32;
    std::vector<NvmeDrive> found;
    for (int i = 0; i < kMostDrives; ++i) {
        const std::wstring path = std::format(L"\\\\.\\PhysicalDrive{}", i);
        const UniqueHandle drive = OpenDrive(path);
        if (!IsValid(drive)) continue;

        alignas(STORAGE_DEVICE_DESCRIPTOR) std::array<char, 1024> answer{};
        if (!Query(drive.get(), StorageDeviceProperty, answer)) continue;
        answer.back() = '\0';
        const auto& descriptor = *reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(answer.data());
        if (descriptor.BusType != BusTypeNvme) continue;

        NvmeDrive each{.path = path};
        const DWORD name = descriptor.ProductIdOffset; // 0 = none
        if (name > 0 && name < answer.size()) each.model = Trim(answer.data() + name);
        if (ReadTemperature(each)) found.push_back(std::move(each));
    }
    return found;
}

std::optional<double> ReadTemperature(const NvmeDrive& drive)
{
    const UniqueHandle opened = OpenDrive(drive.path);
    if (!IsValid(opened)) return std::nullopt;

    // An SSD can have several sensors. The first one stands for the whole drive.
    alignas(STORAGE_TEMPERATURE_DATA_DESCRIPTOR) std::array<char, 1024> answer{};
    if (!Query(opened.get(), StorageDeviceTemperatureProperty, answer)) return std::nullopt;
    const auto& descriptor = *reinterpret_cast<const STORAGE_TEMPERATURE_DATA_DESCRIPTOR*>(answer.data());
    if (descriptor.InfoCount == 0) return std::nullopt;
    return Checked(descriptor.TemperatureInfo[0].Temperature);
}

} // namespace tidal
