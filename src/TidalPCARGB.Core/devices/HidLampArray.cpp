#include "devices/HidLampArray.h"

#include "common/Log.h"

#include <algorithm>
#include <array>
#include <format>
#include <numeric>
#include <utility>

namespace tidal {

namespace lamparray {

namespace {

// Collections that hold each report, from the HID Usage Tables.
constexpr uint16_t kAttributesReport = 0x02;
constexpr uint16_t kLampRequestReport = 0x20;
constexpr uint16_t kLampResponseReport = 0x22;
constexpr uint16_t kMultiUpdateReport = 0x50;
constexpr uint16_t kRangeUpdateReport = 0x60;
constexpr uint16_t kControlReport = 0x70;

// Payload bytes of each report in the standard layout.
constexpr size_t kAttributesBytes = 22;
constexpr size_t kLampRequestBytes = 2;
constexpr size_t kLampResponseBytes = 28;
constexpr size_t kMultiUpdateBytes = 50;
constexpr size_t kRangeUpdateBytes = 9;
constexpr size_t kControlBytes = 1;

constexpr uint8_t kUpdateComplete = 1;
constexpr uint8_t kFullIntensity = 255;

uint16_t Read16(std::span<const uint8_t> data, size_t at)
{
    return static_cast<uint16_t>(data[at] | (data[at + 1] << 8));
}

uint32_t Read32(std::span<const uint8_t> data, size_t at)
{
    return static_cast<uint32_t>(Read16(data, at)) | (static_cast<uint32_t>(Read16(data, at + 2)) << 16);
}

void Write16(std::vector<uint8_t>& data, size_t at, uint16_t value)
{
    data[at] = static_cast<uint8_t>(value & 0xFF);
    data[at + 1] = static_cast<uint8_t>(value >> 8);
}

} // namespace

std::optional<Reports> FindReports(std::span<const HidFeatureField> fields)
{
    // A report is accepted only when its total size matches the standard layout.
    const auto find = [&](uint16_t collection, size_t expectedBytes) -> uint8_t {
        uint8_t id = 0;
        size_t bits = 0;
        for (const HidFeatureField& field : fields) {
            if (field.collectionPage != kUsagePage || field.collectionUsage != collection) continue;
            id = field.reportId;
            bits += static_cast<size_t>(field.bits) * field.count;
        }
        return bits == expectedBytes * 8 ? id : uint8_t{0};
    };

    const Reports reports{.attributes = find(kAttributesReport, kAttributesBytes),
                          .lampRequest = find(kLampRequestReport, kLampRequestBytes),
                          .lampResponse = find(kLampResponseReport, kLampResponseBytes),
                          .multiUpdate = find(kMultiUpdateReport, kMultiUpdateBytes),
                          .rangeUpdate = find(kRangeUpdateReport, kRangeUpdateBytes),
                          .control = find(kControlReport, kControlBytes)};
    const bool complete = reports.attributes && reports.lampRequest && reports.lampResponse && reports.multiUpdate &&
                          reports.rangeUpdate && reports.control;
    return complete ? std::optional(reports) : std::nullopt;
}

Attributes ParseAttributes(std::span<const uint8_t> report)
{
    // ID, lamp count (16 bit), width, height, depth, kind, minimum update interval (32 bit each)
    if (report.size() < 1 + kAttributesBytes) return {};
    return {.lampCount = Read16(report, 1), .kind = Read32(report, 15), .minUpdateMicroseconds = Read32(report, 19)};
}

Lamp ParseLamp(std::span<const uint8_t> report)
{
    // ID, lamp (16 bit), x, y, z, latency, purpose (32 bit each), 5 level counts, key
    if (report.size() < 1 + kLampResponseBytes) return {};
    return {.id = Read16(report, 1),
            .x = static_cast<float>(Read32(report, 3)) / 1000.0f, // Micrometers
            .y = static_cast<float>(Read32(report, 7)) / 1000.0f,
            .key = report[28]};
}

std::vector<uint8_t> MultiUpdate(const Reports& reports, size_t size, std::span<const LampColor> lamps, bool last)
{
    // ID, lamp count, flags, 8 lamp IDs (16 bit), 8 colors (red, green, blue, intensity)
    std::vector<uint8_t> report(std::max(size, 1 + kMultiUpdateBytes));
    const size_t count = std::min(lamps.size(), kLampsPerUpdate);
    report[0] = reports.multiUpdate;
    report[1] = static_cast<uint8_t>(count);
    report[2] = last ? kUpdateComplete : 0;
    for (size_t i = 0; i < count; ++i) {
        Write16(report, 3 + i * 2, lamps[i].id);
        uint8_t* color = &report[19 + i * 4];
        color[0] = lamps[i].color.r;
        color[1] = lamps[i].color.g;
        color[2] = lamps[i].color.b;
        color[3] = kFullIntensity;
    }
    return report;
}

std::vector<uint8_t> RangeUpdate(const Reports& reports, size_t size, uint16_t first, uint16_t last, Rgb color)
{
    // ID, flags, first lamp, last lamp (16 bit), red, green, blue, intensity
    std::vector<uint8_t> report(std::max(size, 1 + kRangeUpdateBytes));
    report[0] = reports.rangeUpdate;
    report[1] = kUpdateComplete;
    Write16(report, 2, first);
    Write16(report, 4, last);
    report[6] = color.r;
    report[7] = color.g;
    report[8] = color.b;
    report[9] = kFullIntensity;
    return report;
}

std::string_view KeyName(uint8_t key)
{
    static constexpr std::array<std::string_view, 0x66> kNames{
        "",      "",      "",      "",       "A",     "B",     "C",     "D",     "E",     "F",      // 0x00
        "G",     "H",     "I",     "J",      "K",     "L",     "M",     "N",     "O",     "P",      // 0x0A
        "Q",     "R",     "S",     "T",      "U",     "V",     "W",     "X",     "Y",     "Z",      // 0x14
        "1",     "2",     "3",     "4",      "5",     "6",     "7",     "8",     "9",     "0",      // 0x1E
        "Enter", "Esc",   "Backspace", "Tab", "Space", "-",    "=",     "[",     "]",     "\\",     // 0x28
        "#",     ";",     "'",     "`",      ",",     ".",     "/",     "Caps",  "F1",    "F2",     // 0x32
        "F3",    "F4",    "F5",    "F6",     "F7",    "F8",    "F9",    "F10",   "F11",   "F12",    // 0x3C
        "PrtSc", "ScrLk", "Pause", "Ins",    "Home",  "PgUp",  "Del",   "End",   "PgDn",  "Right",  // 0x46
        "Left",  "Down",  "Up",    "Num",    "Num /", "Num *", "Num -", "Num +", "Num Enter", "Num 1", // 0x50
        "Num 2", "Num 3", "Num 4", "Num 5",  "Num 6", "Num 7", "Num 8", "Num 9", "Num 0", "Num .",  // 0x5A
        "\\",    "Menu"};                                                                          // 0x64
    static constexpr std::array<std::string_view, 8> kModifiers{"Ctrl",       "Shift",       "Alt",       "Win",
                                                                "Right Ctrl", "Right Shift", "Right Alt", "Right Win"};
    if (key >= 0xE0 && key <= 0xE7) return kModifiers[key - 0xE0];
    return key < kNames.size() ? kNames[key] : std::string_view{};
}

std::vector<LedInfo> LayOutKeys(std::span<const Lamp> lamps)
{
    constexpr float kPitch = 19.05f; // Standard distance between keys
    constexpr float kGap = 1.5f;     // Visible gap between keycaps
    constexpr float kWidest = 7 * kPitch;
    constexpr float kRowTolerance = 1.0f;

    // Only these keys can be wider than normal. For all others, a gap to the left is just a gap.
    const auto canBeWide = [](uint8_t key) {
        return key == 0x00 || key == 0x28 || (key >= 0x2A && key <= 0x2C) || key == 0x31 || key == 0x39 ||
               key == 0x65 || key >= 0xE0;
    };
    const auto isTall = [](uint8_t key) { return key == 0x57 || key == 0x58; }; // Num + and Num Enter

    // Group the lamps into rows, then go through each row from left to right.
    std::vector<size_t> order(lamps.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::ranges::sort(order, {}, [&](size_t i) { return lamps[i].y; });
    std::vector<int> rows(lamps.size());
    for (size_t n = 1; n < order.size(); ++n) {
        const bool newRow = lamps[order[n]].y - lamps[order[n - 1]].y > kRowTolerance;
        rows[order[n]] = rows[order[n - 1]] + (newRow ? 1 : 0);
    }
    std::ranges::sort(order, {}, [&](size_t i) { return std::pair(rows[i], lamps[i].x); });

    float leftEdge = 0;
    if (!lamps.empty()) leftEdge = std::ranges::min(lamps, {}, &Lamp::x).x - kPitch / 2;

    std::vector<LedInfo> leds(lamps.size());
    int currentRow = -1;
    float previousRight = leftEdge;
    for (const size_t i : order) {
        const Lamp& lamp = lamps[i];
        if (rows[i] != currentRow) {
            currentRow = rows[i];
            previousRight = leftEdge;
        }
        float width = kPitch;
        if (canBeWide(lamp.key)) {
            // The key is centered on its lamp, so the free space to its left is half of it.
            const float fitted = 2 * (lamp.x - previousRight);
            if (fitted >= kPitch * 0.9f && fitted <= kWidest) width = fitted;
        }
        previousRight = lamp.x + width / 2;

        const std::string_view name = KeyName(lamp.key);
        leds[i] = {.name = std::string(name.empty() ? std::string_view("Fn") : name),
                   .x = lamp.x,
                   .y = lamp.y,
                   .width = width - kGap,
                   .height = (isTall(lamp.key) ? 2 * kPitch : kPitch) - kGap};
    }
    return leds;
}

} // namespace lamparray

namespace {

using namespace lamparray;

constexpr uint32_t kKindKeyboard = 1;
constexpr uint32_t kKindMouse = 2;
constexpr uint16_t kMaxLamps = 2048;

std::string VendorName(uint16_t vendorId)
{
    switch (vendorId) {
    case 0x0B05: return "ASUS";
    case 0x046D: return "Logitech";
    case 0x1532: return "Razer";
    case 0x1038: return "SteelSeries";
    case 0x1B1C: return "Corsair";
    case 0x0951: return "HyperX";
    default: return "";
    }
}

} // namespace

HidLampArray::HidLampArray(std::unique_ptr<HidPort> port, const Reports& reports, size_t reportSize)
    : port_(std::move(port)), reports_(reports), reportSize_(reportSize)
{
}

std::unique_ptr<HidLampArray> HidLampArray::Create(std::unique_ptr<HidPort> port, const HidInfo& hid,
                                                   std::span<const HidFeatureField> fields, std::string id,
                                                   std::string name)
{
    const auto reports = FindReports(fields);
    if (!reports || hid.featureLength < 1 + kMultiUpdateBytes) {
        LogWarning("{} does not use the standard LampArray layout", name);
        return nullptr;
    }

    std::vector<uint8_t> buffer(hid.featureLength);
    buffer[0] = reports->attributes;
    if (!port->GetFeature(buffer)) {
        LogWarning("{} did not report its lamps", name);
        return nullptr;
    }
    const Attributes attributes = ParseAttributes(buffer);
    if (attributes.lampCount == 0 || attributes.lampCount > kMaxLamps) {
        LogWarning("{} reported {} lamps, which cannot be right", name, attributes.lampCount);
        return nullptr;
    }

    // Ask for the first lamp. After every reply the device moves on to the next one by itself.
    std::vector<Lamp> lamps;
    for (uint16_t next = 0; next < attributes.lampCount; ++next) {
        const auto read = [&]() -> std::optional<Lamp> {
            std::ranges::fill(buffer, uint8_t{0});
            buffer[0] = reports->lampResponse;
            if (!port->GetFeature(buffer)) return std::nullopt;
            return ParseLamp(buffer);
        };
        const auto select = [&] {
            std::ranges::fill(buffer, uint8_t{0});
            buffer[0] = reports->lampRequest;
            buffer[1] = static_cast<uint8_t>(next & 0xFF);
            buffer[2] = static_cast<uint8_t>(next >> 8);
            return port->SetFeature(buffer);
        };

        if (next == 0 && !select()) return nullptr;
        auto lamp = read();
        // Another program may have moved the position (Windows reads it too), so ask again explicitly.
        if (lamp && lamp->id != next && select()) lamp = read();
        if (!lamp || lamp->id != next) {
            LogWarning("{} did not describe lamp {}", name, next);
            return nullptr;
        }
        lamps.push_back(*lamp);
    }

    std::unique_ptr<HidLampArray> device(new HidLampArray(std::move(port), *reports, hid.featureLength));
    const bool keyboard = attributes.kind == kKindKeyboard;
    ZoneInfo zone{.id = "lamps", .name = keyboard ? "Keys" : "Lights"};
    if (keyboard) {
        zone.leds = LayOutKeys(lamps);
    } else {
        for (const Lamp& lamp : lamps) zone.leds.push_back({.x = lamp.x, .y = lamp.y});
    }
    device->lamps_ = std::move(lamps);

    device->info_ = {.id = std::move(id),
                     .name = std::move(name),
                     .vendor = VendorName(hid.vendorId),
                     .kind = keyboard                              ? DeviceKind::Keyboard
                             : attributes.kind == kKindMouse ? DeviceKind::Mouse
                                                             : DeviceKind::Other,
                     .connection = std::format("USB {:04X}:{:04X}", hid.vendorId, hid.productId),
                     .details = std::format("HID LampArray, {} LEDs", attributes.lampCount),
                     .zones = {std::move(zone)}};
    if (attributes.minUpdateMicroseconds > 0) {
        const int fastest = static_cast<int>(1'000'000 / attributes.minUpdateMicroseconds);
        device->info_.framesPerSecond = std::clamp(fastest, 1, 30);
    }
    return device;
}

bool HidLampArray::SetFirmwareControl(bool on)
{
    std::vector<uint8_t> report(reportSize_);
    report[0] = reports_.control;
    report[1] = on ? 1 : 0;
    return port_->SetFeature(report);
}

bool HidLampArray::Begin()
{
    last_.clear();
    // Some devices only react when this value changes. If Windows had already set it, they would go on
    // with their own effect and ignore all colors.
    return SetFirmwareControl(true) && SetFirmwareControl(false);
}

bool HidLampArray::Show(const Frame& frame, bool everything)
{
    if (frame.empty() || frame[0].size() != lamps_.size()) return false;
    const std::vector<Rgb>& colors = frame[0];

    // Windows Dynamic Lighting or the vendor software may have handed control back to the firmware.
    if (everything && !SetFirmwareControl(false)) return false;

    std::vector<LampColor> changed;
    for (size_t i = 0; i < colors.size(); ++i) {
        if (everything || last_.size() != colors.size() || last_[i] != colors[i]) {
            changed.push_back({lamps_[i].id, colors[i]});
        }
    }
    if (changed.empty()) return true;

    const bool sameColor = std::ranges::all_of(colors, [&](Rgb color) { return color == colors.front(); });
    if (sameColor) {
        // One report instead of many.
        const auto update = RangeUpdate(reports_, reportSize_, lamps_.front().id, lamps_.back().id, colors.front());
        if (!port_->SetFeature(update)) return false;
    } else {
        const std::span<const LampColor> all(changed);
        for (size_t first = 0; first < all.size(); first += kLampsPerUpdate) {
            const auto part = all.subspan(first, std::min(kLampsPerUpdate, all.size() - first));
            const bool last = first + kLampsPerUpdate >= all.size();
            if (!port_->SetFeature(MultiUpdate(reports_, reportSize_, part, last))) return false;
        }
    }
    last_ = colors;
    return true;
}

void HidLampArray::End()
{
    SetFirmwareControl(true);
}

} // namespace tidal
