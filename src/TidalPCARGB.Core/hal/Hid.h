#pragma once
#include "common/Win32.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace tidal {

struct HidInfo {
    std::wstring path;
    uint16_t vendorId = 0;
    uint16_t productId = 0;
    uint16_t usagePage = 0;
    uint16_t usage = 0;
    uint16_t featureLength = 0;
    uint16_t outputLength = 0;
};

// One field of a feature report, as described by the device itself.
struct HidFeatureField {
    uint8_t reportId = 0;
    uint16_t collectionPage = 0;
    uint16_t collectionUsage = 0;
    uint16_t usagePage = 0;
    uint16_t usage = 0;
    uint16_t bits = 0;
    uint16_t count = 0;
};

// Feature report access. An interface, so drivers can be tested without hardware.
class HidPort {
public:
    virtual ~HidPort() = default;

    // report[0] is the report ID.
    virtual bool SetFeature(std::span<const uint8_t> report) = 0;

    // report[0] must hold the report ID on entry. The whole span is overwritten.
    virtual bool GetFeature(std::span<uint8_t> report) = 0;
};

class HidDevice final : public HidPort {
public:
    // Returns null and logs the reason when the device cannot be opened.
    static std::unique_ptr<HidDevice> Open(const std::wstring& path);

    bool SetFeature(std::span<const uint8_t> report) override;
    bool GetFeature(std::span<uint8_t> report) override;

    std::string ProductName() const;
    std::vector<HidFeatureField> FeatureFields() const;

private:
    explicit HidDevice(UniqueHandle handle) : handle_(std::move(handle)) {}

    UniqueHandle handle_;
};

// Commands that the device answers (output and input reports). An interface for the same reason.
class HidCommandPort {
public:
    virtual ~HidCommandPort() = default;

    // command[0] is the report ID. The size must be HidInfo::outputLength.
    virtual bool Write(std::span<const uint8_t> command) = 0;

    // The next answer, or false when none comes in time. answer[0] is the report ID.
    virtual bool Read(std::span<uint8_t> answer, std::chrono::milliseconds timeout) = 0;
};

class HidCommandDevice final : public HidCommandPort {
public:
    // Returns null and logs the reason when the device cannot be opened.
    static std::unique_ptr<HidCommandDevice> Open(const std::wstring& path);

    bool Write(std::span<const uint8_t> command) override;
    bool Read(std::span<uint8_t> answer, std::chrono::milliseconds timeout) override;

private:
    explicit HidCommandDevice(UniqueHandle handle) : handle_(std::move(handle)) {}
    bool Finish(BOOL started, OVERLAPPED& transfer, std::chrono::milliseconds timeout) const;

    UniqueHandle handle_;
    UniqueHandle done_{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
};

// Every HID interface that is connected right now. Sends nothing to the devices.
std::vector<HidInfo> EnumerateHid();

} // namespace tidal
