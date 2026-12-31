#include "devices/AsusKeyboard.h"

#include "common/Log.h"

#include <algorithm>
#include <format>

namespace tidal {

namespace asuskeyboard {

namespace {

constexpr uint8_t kCommandAsk = 0x12;
constexpr uint8_t kAskVersion = 0x00;
constexpr uint8_t kCommandColors = 0xC0;
constexpr uint8_t kColorsPerKey = 0x81;

struct Key {
    uint8_t usage;
    uint8_t number; // Goes down the columns of the keyboard, 8 numbers for each
};

constexpr Key kKeys[]{
    // Esc to PgDn
    {0x29, 0x00}, {0x3A, 0x10}, {0x3B, 0x18}, {0x3C, 0x20}, {0x3D, 0x28}, {0x3E, 0x30}, {0x3F, 0x38}, {0x40, 0x40},
    {0x41, 0x48}, {0x42, 0x58}, {0x43, 0x60}, {0x44, 0x68}, {0x45, 0x70}, {0x4C, 0x80}, {0x49, 0x78}, {0x4B, 0x88},
    {0x4E, 0x90},
    // ` to Num -
    {0x35, 0x01}, {0x1E, 0x09}, {0x1F, 0x11}, {0x20, 0x19}, {0x21, 0x21}, {0x22, 0x29}, {0x23, 0x31}, {0x24, 0x39},
    {0x25, 0x41}, {0x26, 0x49}, {0x27, 0x51}, {0x2D, 0x59}, {0x2E, 0x61}, {0x2A, 0x71}, {0x53, 0x79}, {0x54, 0x81},
    {0x55, 0x89}, {0x56, 0x91},
    // Tab to Num +
    {0x2B, 0x02}, {0x14, 0x0A}, {0x1A, 0x12}, {0x08, 0x1A}, {0x15, 0x22}, {0x17, 0x2A}, {0x1C, 0x32}, {0x18, 0x3A},
    {0x0C, 0x42}, {0x12, 0x4A}, {0x13, 0x52}, {0x2F, 0x5A}, {0x30, 0x62}, {0x31, 0x72}, {0x5F, 0x7A}, {0x60, 0x82},
    {0x61, 0x8A}, {0x57, 0x92},
    // Caps to Num 6
    {0x39, 0x03}, {0x04, 0x0B}, {0x16, 0x13}, {0x07, 0x1B}, {0x09, 0x23}, {0x0A, 0x2B}, {0x0B, 0x33}, {0x0D, 0x3B},
    {0x0E, 0x43}, {0x0F, 0x4B}, {0x33, 0x53}, {0x34, 0x5B}, {0x28, 0x73}, {0x5C, 0x7B}, {0x5D, 0x83}, {0x5E, 0x8B},
    // Shift to Num Enter
    {0xE1, 0x04}, {0x1D, 0x14}, {0x1B, 0x1C}, {0x06, 0x24}, {0x19, 0x2C}, {0x05, 0x34}, {0x11, 0x3C}, {0x10, 0x44},
    {0x36, 0x4C}, {0x37, 0x54}, {0x38, 0x5C}, {0xE5, 0x6C}, {0x52, 0x74}, {0x59, 0x7C}, {0x5A, 0x84}, {0x5B, 0x8C},
    {0x58, 0x94},
    // Ctrl to Num .
    {0xE0, 0x05}, {0xE3, 0x0D}, {0xE2, 0x15}, {0x2C, 0x35}, {0x00, 0x55}, {0xE4, 0x5D}, {0x50, 0x6D}, {0x51, 0x75},
    {0x4F, 0x7D}, {0x62, 0x85}, {0x63, 0x8D},
};

} // namespace

std::optional<uint8_t> KeyNumber(uint8_t usage)
{
    const auto found = std::ranges::find(kKeys, usage, &Key::usage);
    return found == std::end(kKeys) ? std::nullopt : std::optional(found->number);
}

std::vector<uint8_t> AskVersion()
{
    std::vector<uint8_t> command(kReportSize);
    command[1] = kCommandAsk;
    command[2] = kAskVersion;
    return command;
}

std::vector<std::vector<uint8_t>> SetColors(std::span<const KeyColor> keys)
{
    std::vector<std::vector<uint8_t>> commands;
    for (; !keys.empty(); keys = keys.subspan(std::min(keys.size(), kKeysPerCommand))) {
        // Report ID, command (2 bytes), keys left, 0, then for each key: number, red, green, blue
        std::vector<uint8_t>& command = commands.emplace_back(kReportSize);
        command[1] = kCommandColors;
        command[2] = kColorsPerKey;
        command[3] = static_cast<uint8_t>(keys.size()); // With these. This is how the keyboard finds the last command.
        for (size_t i = 0; i < std::min(keys.size(), kKeysPerCommand); ++i) {
            uint8_t* key = &command[5 + i * 4];
            key[0] = keys[i].key;
            key[1] = keys[i].color.r;
            key[2] = keys[i].color.g;
            key[3] = keys[i].color.b;
        }
    }
    return commands;
}

} // namespace asuskeyboard

using namespace asuskeyboard;

AsusKeyboard::AsusKeyboard(std::unique_ptr<HidCommandPort> port, std::unique_ptr<HidLampArray> lamps)
    : port_(std::move(port)), lamps_(std::move(lamps)), info_(lamps_->Info())
{
}

std::unique_ptr<AsusKeyboard> AsusKeyboard::Create(std::unique_ptr<HidCommandPort> port,
                                                   std::unique_ptr<HidLampArray> lamps)
{
    std::unique_ptr<AsusKeyboard> keyboard(new AsusKeyboard(std::move(port), std::move(lamps)));
    DeviceInfo& info = keyboard->info_;
    std::vector<uint8_t> version;
    if (keyboard->port_->Write(AskVersion())) version = keyboard->Answer(kCommandAsk);
    if (version.empty()) {
        LogWarning("{} does not answer to the commands of ASUS", info.name);
        return nullptr;
    }

    const auto keys = keyboard->lamps_->Lamps();
    for (size_t i = 0; i < keys.size(); ++i) {
        keyboard->keys_.push_back(KeyNumber(keys[i].key));
        if (!keyboard->keys_.back()) LogWarning("{}: the key {} stays dark", info.name, info.zones[0].leds[i].name);
    }
    info.details = std::format("ASUS Aura, {} keys, firmware {:X}.{:02X}.{:02X}", keys.size(), version[7],
                               version[6], version[5]);
    return keyboard;
}

std::vector<uint8_t> AsusKeyboard::Answer(uint8_t command)
{
    using std::chrono::steady_clock;
    constexpr std::chrono::milliseconds kPatience{100}; // Measured: at most 3

    const auto deadline = steady_clock::now() + kPatience;
    std::vector<uint8_t> answer(kReportSize);
    for (;;) {
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - steady_clock::now());
        if (left.count() <= 0 || !port_->Read(answer, left)) return {};
        // Armoury Crate uses the same channel, so there can be answers that are not for us.
        if (answer[1] == command) return answer;
    }
}

bool AsusKeyboard::Begin()
{
    last_.clear();
    return true;
}

bool AsusKeyboard::Show(const Frame& frame, bool everything)
{
    if (frame.empty() || frame[0].size() != keys_.size()) return false;
    const std::vector<Rgb>& colors = frame[0];

    if (!everything && colors == last_) return true;

    // Windows Dynamic Lighting may have switched the keyboard over to HID LampArray, where it stays dark.
    if (everything) lamps_->End();

    std::vector<KeyColor> picture;
    for (size_t i = 0; i < colors.size(); ++i) {
        if (keys_[i]) picture.push_back({*keys_[i], colors[i]});
    }
    for (const std::vector<uint8_t>& command : SetColors(picture)) {
        if (!port_->Write(command)) return false;
    }
    if (Answer(kCommandColors).empty()) return false;
    last_ = colors;
    return true;
}

} // namespace tidal
