#include "devices/DeviceModels.h"

#include "common/Log.h"
#include "engine/SettingsJson.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <initializer_list>
#include <iterator>

namespace tidal {

namespace {

using nlohmann::json;

constexpr size_t kMaxText = 300;
constexpr int kMaxUsers = 1'000'000;
constexpr uint16_t kAsus = 0x0B05;

struct BadModel {
    std::string reason;
};

const json& Field(const json& object, const char* key)
{
    const auto found = object.find(key);
    if (found == object.end()) throw BadModel{std::format("\"{}\" is missing", key)};
    return *found;
}

std::string Text(const json& object, const char* key)
{
    const json& value = Field(object, key);
    if (!value.is_string()) throw BadModel{std::format("\"{}\" must be a text", key)};
    const std::string& text = value.get_ref<const std::string&>();
    if (text.empty() || text.size() > kMaxText) throw BadModel{std::format("\"{}\" is empty or too long", key)};
    return text;
}

int Number(const json& object, const char* key, int max)
{
    const json& value = Field(object, key);
    if (!value.is_number_unsigned() || value.get<uint64_t>() > static_cast<uint64_t>(max)) {
        throw BadModel{std::format("\"{}\" must be a whole number from 0 to {}", key, max)};
    }
    return value.get<int>();
}

// A misspelled field would otherwise go unnoticed.
void AllowOnly(const json& object, std::initializer_list<std::string_view> keys)
{
    for (const auto& [key, value] : object.items()) {
        if (std::ranges::find(keys, key) == keys.end()) throw BadModel{std::format("\"{}\" does not belong here", key)};
    }
}

uint16_t ParseHexNumber(std::string_view text, size_t digits, const char* key)
{
    uint16_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    if (text.size() != digits || error != std::errc{} || end != text.data() + text.size()) {
        throw BadModel{std::format("\"{}\" has a wrong format", key)};
    }
    return value;
}

// "0B05:1B30": numbers with 4 hexadecimal digits each.
template <size_t N>
std::array<uint16_t, N> Ids(const json& object, const char* key)
{
    const std::string text = Text(object, key);
    if (text.size() != N * 5 - 1) throw BadModel{std::format("\"{}\" has a wrong format", key)};
    std::array<uint16_t, N> ids{};
    for (size_t i = 0; i < N; ++i) {
        if (i > 0 && text[i * 5 - 1] != ':') throw BadModel{std::format("\"{}\" has a wrong format", key)};
        ids[i] = ParseHexNumber(std::string_view(text).substr(i * 5, 4), 4, key);
    }
    return ids;
}

std::vector<ite8297::OnboardZone> Zones(const json& object)
{
    const json& list = Field(object, "zones");
    if (!list.is_array()) throw BadModel{"\"zones\" must be a list"};

    std::vector<ite8297::OnboardZone> zones;
    for (const json& item : list) {
        if (!item.is_object()) throw BadModel{"A zone must be an object"};
        AllowOnly(item, {"id", "name", "output"});
        ite8297::OnboardZone zone{.id = Text(item, "id"),
                                  .name = Text(item, "name"),
                                  .output = static_cast<uint8_t>(Number(item, "output", ite8297::kLastOnboardOutput))};
        const bool validId = std::ranges::all_of(
            zone.id, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
        // The driver uses "argb-1" and "argb-2" itself.
        if (!validId || zone.id.starts_with("argb-")) throw BadModel{std::format("Not possible as a zone ID: {}", zone.id)};
        for (const auto& other : zones) {
            if (other.id == zone.id || other.output == zone.output) {
                throw BadModel{std::format("Two zones have the same ID or output: {}", zone.id)};
            }
        }
        zones.push_back(std::move(zone));
    }
    if (zones.empty()) throw BadModel{"\"zones\" is empty"};
    return zones;
}

DeviceKind UnlitKind(const std::string& name)
{
    if (name == "mouse") return DeviceKind::Mouse;
    if (name == "keyboard") return DeviceKind::Keyboard;
    if (name == "other") return DeviceKind::Other;
    throw BadModel{std::format("Unknown kind: {}", name)};
}

DeviceModel ParseModel(std::string_view text)
{
    const json root = ParseJson(text);
    if (!root.is_object()) throw BadModel{"Not a JSON object"};

    DeviceModel model{.name = Text(root, "name")};
    const std::string driver = Text(root, "driver");
    if (driver == "none") {
        AllowOnly(root, {"driver", "name", "usb", "kind", "title", "message"});
        const auto usb = Ids<2>(root, "usb");
        model.kind = UnlitKind(Text(root, "kind"));
        model.usbVendor = usb[0];
        model.usbProduct = usb[1];
        model.title = Text(root, "title");
        model.message = Text(root, "message");
        return model;
    }

    model.trust.confirmedBy = Number(root, "confirmedBy", kMaxUsers);
    if (root.contains("problem")) model.trust.problem = Text(root, "problem");

    if (driver == "ite8297") {
        AllowOnly(root, {"driver", "name", "board", "zones", "confirmedBy", "problem"});
        model.driver = DeviceModel::Driver::Ite8297;
        model.kind = DeviceKind::Motherboard;
        model.board = Text(root, "board");
        model.zones = Zones(root);
    } else if (driver == "asus-keyboard") {
        AllowOnly(root, {"driver", "name", "usb", "confirmedBy", "problem"});
        const auto usb = Ids<2>(root, "usb");
        if (usb[0] != kAsus) throw BadModel{"This driver is only for keyboards of ASUS (0B05)"};
        model.driver = DeviceModel::Driver::AsusKeyboard;
        model.kind = DeviceKind::Keyboard;
        model.usbVendor = usb[0];
        model.usbProduct = usb[1];
    } else if (driver == "gigabyte-gpu") {
        AllowOnly(root, {"driver", "name", "pci", "i2cAddress", "confirmedBy", "problem"});
        const auto pci = Ids<4>(root, "pci");
        const auto address = static_cast<uint8_t>(ParseHexNumber(Text(root, "i2cAddress"), 2, "i2cAddress"));
        // The same wires can reach a voltage controller, so a file cannot choose any address it likes.
        if (!AdlLibrary::IsAllowedAddress(address)) {
            throw BadModel{std::format("The I2C address {:02X} is not allowed", address)};
        }
        model.driver = DeviceModel::Driver::GigabyteGpu;
        model.kind = DeviceKind::GraphicsCard;
        model.gpu = {.vendorId = pci[0], .deviceId = pci[1], .subVendorId = pci[2], .subDeviceId = pci[3],
                     .address = address, .name = model.name};
    } else {
        throw BadModel{std::format("Unknown driver: {}", driver)};
    }
    return model;
}

bool SameGpu(const gigabytegpu::Model& a, const gigabytegpu::Model& b)
{
    return a.vendorId == b.vendorId && a.deviceId == b.deviceId && a.subVendorId == b.subVendorId &&
           a.subDeviceId == b.subDeviceId;
}

} // namespace

DeviceModels DeviceModels::Load(const std::filesystem::path& folder)
{
    DeviceModels models;
    std::vector<std::filesystem::path> files;
    std::error_code error;
    for (std::filesystem::directory_iterator entry(folder, error), end; !error && entry != end; entry.increment(error)) {
        if (entry->path().extension() == L".json") files.push_back(entry->path());
    }
    std::ranges::sort(files);

    for (const std::filesystem::path& file : files) {
        std::ifstream stream(file, std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
        const std::string mistake = models.Add(text);
        if (!mistake.empty()) LogError("The device file {} is skipped: {}", Narrow(file.filename().native()), mistake);
    }
    if (models.Count() == 0) {
        LogError("There are no device files in {}. Install TidalPCARGB again", Narrow(folder.native()));
    }
    return models;
}

std::string DeviceModels::Add(std::string_view text)
{
    try {
        DeviceModel model = ParseModel(text);
        const bool known = std::ranges::any_of(models_, [&](const DeviceModel& other) {
            return (model.usbVendor != 0 && model.usbVendor == other.usbVendor && model.usbProduct == other.usbProduct) ||
                   (!model.board.empty() && model.board == other.board) ||
                   (model.gpu.vendorId != 0 && SameGpu(model.gpu, other.gpu));
        });
        if (known) return "Another file is for the same device";
        models_.push_back(std::move(model));
        return {};
    } catch (const BadModel& bad) {
        return bad.reason;
    }
}

const DeviceModel* DeviceModels::FindUsb(uint16_t vendorId, uint16_t productId) const
{
    for (const DeviceModel& model : models_) {
        if (vendorId != 0 && model.usbVendor == vendorId && model.usbProduct == productId) return &model;
    }
    return nullptr;
}

const DeviceModel* DeviceModels::FindBoard(std::string_view name) const
{
    for (const DeviceModel& model : models_) {
        if (!name.empty() && model.board == name) return &model;
    }
    return nullptr;
}

const DeviceModel* DeviceModels::FindGpu(const GpuInfo& gpu) const
{
    const gigabytegpu::Model wanted{.vendorId = gpu.vendorId, .deviceId = gpu.deviceId,
                                    .subVendorId = gpu.subVendorId, .subDeviceId = gpu.subDeviceId};
    for (const DeviceModel& model : models_) {
        if (model.driver == DeviceModel::Driver::GigabyteGpu && SameGpu(model.gpu, wanted)) return &model;
    }
    return nullptr;
}

} // namespace tidal
