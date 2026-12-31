#pragma once
#include "K3Lamps.h"
#include "Test.h"
#include "devices/HidLampArray.h"

#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <vector>

// The HID LampArray side of a simulated ASUS TUF Gaming K3 Gen II.
namespace tidal::testing {

inline constexpr size_t kLampReportSize = 51;

// The report layout of the real keyboard.
inline std::vector<HidFeatureField> RealFields()
{
    std::vector<HidFeatureField> fields;
    const auto add = [&](uint8_t report, uint16_t collection, uint16_t bits, uint16_t count) {
        fields.push_back({.reportId = report, .collectionPage = 0x59, .collectionUsage = collection, .bits = bits, .count = count});
    };
    add(1, 0x02, 16, 1);
    for (int i = 0; i < 5; ++i) add(1, 0x02, 32, 1);
    add(2, 0x20, 16, 1);
    add(3, 0x22, 16, 1);
    for (int i = 0; i < 5; ++i) add(3, 0x22, 32, 1);
    for (int i = 0; i < 6; ++i) add(3, 0x22, 8, 1);
    add(4, 0x50, 8, 1);
    add(4, 0x50, 8, 1);
    add(4, 0x50, 16, 8);
    for (int i = 0; i < 32; ++i) add(4, 0x50, 8, 1);
    add(5, 0x60, 8, 1);
    add(5, 0x60, 16, 1);
    add(5, 0x60, 16, 1);
    for (int i = 0; i < 4; ++i) add(5, 0x60, 8, 1);
    add(6, 0x70, 8, 1);
    return fields;
}

struct LampArrayState {
    bool firmwareControl = true;
    uint16_t next = 0;
    std::map<int, Rgb> pending;
    std::map<int, Rgb> shown;
    int reports = 0;
    int stealPositionAt = -1; // Another program asks for a lamp in between
    bool ignoresColors = false; // Runs its own effect until the control value really changes
};

class FakeLampArray final : public HidPort {
public:
    explicit FakeLampArray(LampArrayState& state) : state_(state) {}

    bool SetFeature(std::span<const uint8_t> report) override
    {
        CHECK_EQUAL(report.size(), kLampReportSize);
        ++state_.reports;
        switch (report[0]) {
        case 2:
            state_.next = static_cast<uint16_t>(report[1] | (report[2] << 8));
            return true;
        case 4:
            CHECK(!state_.firmwareControl);
            CHECK(report[1] >= 1 && report[1] <= 8);
            for (size_t i = 0; i < report[1]; ++i) {
                const int id = report[3 + i * 2] | (report[4 + i * 2] << 8);
                CHECK(id < 97);
                CHECK_EQUAL(int{report[22 + i * 4]}, 255);
                state_.pending[id] = {report[19 + i * 4], report[20 + i * 4], report[21 + i * 4]};
            }
            if ((report[2] & 1) && !state_.ignoresColors) state_.shown = state_.pending;
            return true;
        case 5:
            CHECK(!state_.firmwareControl);
            for (int id = report[2] | (report[3] << 8); id <= (report[4] | (report[5] << 8)); ++id) {
                state_.pending[id] = {report[6], report[7], report[8]};
            }
            if ((report[1] & 1) && !state_.ignoresColors) state_.shown = state_.pending;
            return true;
        case 6:
            state_.firmwareControl = report[1] != 0;
            if (state_.firmwareControl) state_.ignoresColors = false;
            return true;
        default:
            return false;
        }
    }

    bool GetFeature(std::span<uint8_t> report) override
    {
        const auto put32 = [&](size_t at, uint32_t value) { std::memcpy(&report[at], &value, 4); };
        if (report[0] == 1) {
            report[1] = 97;
            put32(3, 385'100);
            put32(7, 152'700);
            put32(15, 1);
            put32(19, 16'000);
            return true;
        }
        if (report[0] != 3) return false;
        if (state_.next == state_.stealPositionAt) {
            state_.stealPositionAt = -1;
            state_.next = 40;
        }
        const K3Lamp& lamp = kK3Lamps[state_.next];
        report[1] = static_cast<uint8_t>(state_.next);
        put32(3, static_cast<uint32_t>(std::lround(lamp.x * 1000)));
        put32(7, static_cast<uint32_t>(std::lround(lamp.y * 1000)));
        report[28] = lamp.key;
        state_.next = static_cast<uint16_t>((state_.next + 1) % 97);
        return true;
    }

private:
    LampArrayState& state_;
};

inline std::unique_ptr<HidLampArray> CreateLampArray(LampArrayState& state)
{
    const HidInfo hid{.vendorId = 0x0B05, .productId = 0x1B30, .featureLength = kLampReportSize};
    const auto fields = RealFields();
    return HidLampArray::Create(std::make_unique<FakeLampArray>(state), hid, fields, "usb-0b05-1b30", "K3");
}

} // namespace tidal::testing
