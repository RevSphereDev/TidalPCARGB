#include "hal/Hid.h"

#include "common/Log.h"

// Order matters: the HID headers need windows.h first.
#include <hidsdi.h>

#include <cfgmgr32.h>

#pragma comment(lib, "hid.lib")
#pragma comment(lib, "cfgmgr32.lib")

namespace tidal {

namespace {

constexpr std::chrono::milliseconds kWriteTimeout{500};

struct PreparsedCloser {
    using pointer = PHIDP_PREPARSED_DATA;
    void operator()(PHIDP_PREPARSED_DATA data) const noexcept { ::HidD_FreePreparsedData(data); }
};
using UniquePreparsed = std::unique_ptr<PHIDP_PREPARSED_DATA, PreparsedCloser>;

UniquePreparsed GetPreparsed(HANDLE device)
{
    PHIDP_PREPARSED_DATA data = nullptr;
    if (!::HidD_GetPreparsedData(device, &data)) return nullptr;
    return UniquePreparsed(data);
}

// Access 0 is enough to read attributes, and also works on keyboards and mice Windows keeps for itself.
UniqueHandle OpenPath(const std::wstring& path, DWORD access, DWORD flags = 0)
{
    return UniqueHandle(::CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                      flags, nullptr));
}

UniqueHandle OpenForUse(const std::wstring& path, DWORD flags)
{
    UniqueHandle handle = OpenPath(path, GENERIC_READ | GENERIC_WRITE, flags);
    if (!IsValid(handle)) {
        const DWORD error = ::GetLastError();
        LogWarning("Cannot open HID device {}: {}", Narrow(path), Win32Message(error));
    }
    return handle;
}

} // namespace

std::unique_ptr<HidDevice> HidDevice::Open(const std::wstring& path)
{
    UniqueHandle handle = OpenForUse(path, 0);
    return IsValid(handle) ? std::unique_ptr<HidDevice>(new HidDevice(std::move(handle))) : nullptr;
}

bool HidDevice::SetFeature(std::span<const uint8_t> report)
{
    return ::HidD_SetFeature(handle_.get(), const_cast<uint8_t*>(report.data()), static_cast<ULONG>(report.size())) !=
           FALSE;
}

bool HidDevice::GetFeature(std::span<uint8_t> report)
{
    return ::HidD_GetFeature(handle_.get(), report.data(), static_cast<ULONG>(report.size())) != FALSE;
}

std::string HidDevice::ProductName() const
{
    wchar_t name[128]{};
    if (!::HidD_GetProductString(handle_.get(), name, sizeof(name) - sizeof(wchar_t))) return {};
    return Narrow(name);
}

std::vector<HidFeatureField> HidDevice::FeatureFields() const
{
    const UniquePreparsed preparsed = GetPreparsed(handle_.get());
    HIDP_CAPS caps{};
    if (!preparsed || ::HidP_GetCaps(preparsed.get(), &caps) != HIDP_STATUS_SUCCESS) return {};

    USHORT count = caps.NumberFeatureValueCaps;
    if (count == 0) return {};
    std::vector<HIDP_VALUE_CAPS> values(count);
    if (::HidP_GetValueCaps(HidP_Feature, values.data(), &count, preparsed.get()) != HIDP_STATUS_SUCCESS) return {};
    values.resize(count);

    std::vector<HidFeatureField> fields;
    fields.reserve(values.size());
    for (const HIDP_VALUE_CAPS& value : values) {
        fields.push_back({.reportId = value.ReportID,
                          .collectionPage = value.LinkUsagePage,
                          .collectionUsage = value.LinkUsage,
                          .usagePage = value.UsagePage,
                          .usage = value.IsRange ? value.Range.UsageMin : value.NotRange.Usage,
                          .bits = value.BitSize,
                          .count = value.ReportCount});
    }
    return fields;
}

std::unique_ptr<HidCommandDevice> HidCommandDevice::Open(const std::wstring& path)
{
    UniqueHandle handle = OpenForUse(path, FILE_FLAG_OVERLAPPED);
    return IsValid(handle) ? std::unique_ptr<HidCommandDevice>(new HidCommandDevice(std::move(handle))) : nullptr;
}

bool HidCommandDevice::Write(std::span<const uint8_t> command)
{
    OVERLAPPED transfer{.hEvent = done_.get()};
    return Finish(::WriteFile(handle_.get(), command.data(), static_cast<DWORD>(command.size()), nullptr, &transfer),
                  transfer, kWriteTimeout);
}

bool HidCommandDevice::Read(std::span<uint8_t> answer, std::chrono::milliseconds timeout)
{
    OVERLAPPED transfer{.hEvent = done_.get()};
    return Finish(::ReadFile(handle_.get(), answer.data(), static_cast<DWORD>(answer.size()), nullptr, &transfer),
                  transfer, timeout);
}

bool HidCommandDevice::Finish(BOOL started, OVERLAPPED& transfer, std::chrono::milliseconds timeout) const
{
    if (!started && ::GetLastError() != ERROR_IO_PENDING) return false;
    if (::WaitForSingleObject(done_.get(), static_cast<DWORD>(timeout.count())) != WAIT_OBJECT_0) {
        ::CancelIoEx(handle_.get(), &transfer);
    }
    // Waits for a canceled transfer too, because Windows uses the buffer until it has ended.
    DWORD bytes = 0;
    return ::GetOverlappedResult(handle_.get(), &transfer, &bytes, TRUE) != FALSE;
}

std::vector<HidInfo> EnumerateHid()
{
    GUID hidInterface{};
    ::HidD_GetHidGuid(&hidInterface);

    // The list can grow between the two calls when something is plugged in, so retry.
    std::vector<wchar_t> paths;
    CONFIGRET result = CR_SUCCESS;
    do {
        ULONG length = 0;
        result = ::CM_Get_Device_Interface_List_SizeW(&length, &hidInterface, nullptr,
                                                      CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
        if (result != CR_SUCCESS || length == 0) return {};
        paths.assign(length, L'\0');
        result = ::CM_Get_Device_Interface_ListW(&hidInterface, nullptr, paths.data(), length,
                                                 CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
    } while (result == CR_BUFFER_SMALL);
    if (result != CR_SUCCESS) return {};

    std::vector<HidInfo> found;
    for (const wchar_t* path = paths.data(); *path != L'\0'; path += ::wcslen(path) + 1) {
        const UniqueHandle handle = OpenPath(path, 0);
        if (!IsValid(handle)) continue;

        HIDD_ATTRIBUTES attributes{.Size = sizeof(HIDD_ATTRIBUTES)};
        const UniquePreparsed preparsed = GetPreparsed(handle.get());
        HIDP_CAPS caps{};
        if (!::HidD_GetAttributes(handle.get(), &attributes) || !preparsed ||
            ::HidP_GetCaps(preparsed.get(), &caps) != HIDP_STATUS_SUCCESS) {
            continue;
        }
        found.push_back({.path = path,
                         .vendorId = attributes.VendorID,
                         .productId = attributes.ProductID,
                         .usagePage = caps.UsagePage,
                         .usage = caps.Usage,
                         .featureLength = caps.FeatureReportByteLength,
                         .outputLength = caps.OutputReportByteLength});
    }
    return found;
}

} // namespace tidal
