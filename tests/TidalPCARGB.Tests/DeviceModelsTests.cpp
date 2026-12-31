#include "Test.h"
#include "devices/DeviceModels.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>

using namespace tidal;

namespace {

constexpr const char* kGpu = R"({"driver":"gigabyte-gpu","name":"Card","pci":"1002:747E:1458:2414","i2cAddress":"62","confirmedBy":0})";
constexpr const char* kKeyboard = R"({"driver":"asus-keyboard","name":"Keys","usb":"0B05:1B30","confirmedBy":2})";
constexpr const char* kBoard =
    R"({"driver":"ite8297","name":"Board","board":"B550 TEST","zones":[{"id":"io","name":"I/O","output":4}],"confirmedBy":3})";
constexpr const char* kMouse =
    R"({"driver":"none","name":"Mouse","usb":"0B05:19F4","kind":"mouse","title":"No lights","message":"None"})";

std::filesystem::path DeviceFolder()
{
    std::wstring path(32768, L'\0');
    path.resize(::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return std::filesystem::path(path).parent_path() / L"devices";
}

std::string Replace(std::string text, std::string_view from, std::string_view to)
{
    const size_t at = text.find(from);
    CHECK(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

} // namespace

TEST(Models_every_file_in_the_project_is_right)
{
    const DeviceModels models = DeviceModels::Load(DeviceFolder());
    size_t files = 0;
    for (const auto& entry : std::filesystem::directory_iterator(DeviceFolder())) {
        if (entry.path().extension() == L".json") ++files;
    }
    CHECK(files >= 4);
    CHECK_EQUAL(models.Count(), files); // The log names the file with a mistake.
}

TEST(Models_know_the_devices_of_the_first_pc)
{
    const DeviceModels models = DeviceModels::Load(DeviceFolder());
    const DeviceModel* board = models.FindBoard("X570 AORUS PRO WIFI");
    CHECK(board != nullptr);
    std::vector<std::string> zones;
    for (const auto& zone : board->zones) zones.push_back(std::format("{} {}", zone.id, zone.output));
    CHECK(zones == (std::vector<std::string>{"back-io 0", "pcie 3", "led-cpu 1", "led-c 4"}));

    const DeviceModel* keyboard = models.FindUsb(0x0B05, 0x1B30);
    CHECK(keyboard != nullptr && keyboard->driver == DeviceModel::Driver::AsusKeyboard);
    const DeviceModel* mouse = models.FindUsb(0x0B05, 0x19F4);
    CHECK(mouse != nullptr && mouse->driver == DeviceModel::Driver::None && mouse->kind == DeviceKind::Mouse);
    CHECK(models.FindUsb(0, 0) == nullptr);
    CHECK(models.FindBoard("") == nullptr);
    CHECK(models.FindBoard("X570 AORUS PRO") == nullptr);
}

TEST(Models_graphics_card_needs_an_exact_match)
{
    const DeviceModels models = DeviceModels::Load(DeviceFolder());
    const GpuInfo card{.vendorId = 0x1002, .deviceId = 0x747E, .subVendorId = 0x1458, .subDeviceId = 0x2414};
    CHECK(models.FindGpu(card) != nullptr);
    CHECK_EQUAL(int{models.FindGpu(card)->gpu.address}, 0x62);
    CHECK(models.FindGpu({}) == nullptr);
    for (uint16_t GpuInfo::* field : {&GpuInfo::vendorId, &GpuInfo::deviceId, &GpuInfo::subVendorId, &GpuInfo::subDeviceId}) {
        GpuInfo other = card;
        ++(other.*field);
        CHECK(models.FindGpu(other) == nullptr);
    }
}

TEST(Models_accept_right_files_once)
{
    DeviceModels models;
    for (const char* text : {kGpu, kKeyboard, kBoard, kMouse}) {
        CHECK_EQUAL(models.Add(text), "");
        CHECK(!models.Add(text).empty()); // The same device again
    }
    CHECK_EQUAL(models.Count(), 4u);
    CHECK_EQUAL(models.FindBoard("B550 TEST")->trust.confirmedBy, 3);
}

TEST(Models_reject_files_with_a_mistake)
{
    const std::vector<std::string> bad{
        "", "[]", "{}", "{",
        Replace(kGpu, "\"62\"", "\"2D\""), // Could be a voltage controller
        Replace(kGpu, "\"62\"", "\"0x62\""),
        Replace(kGpu, "\"62\"", "98"),
        Replace(kGpu, "1002:747E:1458:2414", "1002:747E"),
        Replace(kGpu, "1002:747E:1458:2414", "1002:747E:1458:24 4"),
        Replace(kGpu, "1002:747E:1458:2414", "1002-747E-1458-2414"),
        Replace(kGpu, "gigabyte-gpu", "gigabyte-gpu-2"),
        Replace(kGpu, "\"confirmedBy\":0", "\"confirmedBy\":-1"),
        Replace(kGpu, "\"confirmedBy\":0", "\"confirmedBy\":1.5"),
        Replace(kGpu, "\"confirmedBy\":0", "\"confirmedby\":0"),
        Replace(kGpu, "\"confirmedBy\":0", "\"confirmedBy\":0,\"notes\":\"x\""),
        Replace(kKeyboard, "0B05:1B30", "1234:1B30"), // Not ASUS
        Replace(kKeyboard, "\"Keys\"", "\"\""),
        Replace(kBoard, "\"output\":4", "\"output\":8"), // Would be the command "apply"
        Replace(kBoard, "\"id\":\"io\"", "\"id\":\"argb-1\""),
        Replace(kBoard, "\"id\":\"io\"", "\"id\":\"I/O\""),
        Replace(kBoard, R"([{"id":"io","name":"I/O","output":4}])", "[]"),
        Replace(kBoard, R"("output":4})", R"("output":4},{"id":"b","name":"B","output":4})"),
        Replace(kMouse, "\"mouse\"", "\"memory\""),
        Replace(kMouse, "\"title\":\"No lights\",", ""),
    };
    DeviceModels models;
    for (const std::string& text : bad) {
        if (models.Add(text).empty()) Fail(__FILE__, __LINE__, "Accepted: " + text);
    }
    CHECK_EQUAL(models.Count(), 0u);
}

TEST(Models_confirmed_needs_enough_users_and_no_problem)
{
    CHECK(!IsConfirmed(DeviceKind::Keyboard, {.confirmedBy = 2}));
    CHECK(IsConfirmed(DeviceKind::Keyboard, {.confirmedBy = 3}));
    CHECK(!IsConfirmed(DeviceKind::Keyboard, {.confirmedBy = 30, .problem = "The Enter key stays dark"}));
    for (const DeviceKind kind : {DeviceKind::Memory, DeviceKind::GraphicsCard}) {
        CHECK(!IsConfirmed(kind, {.confirmedBy = 4}));
        CHECK(IsConfirmed(kind, {.confirmedBy = 5}));
    }
}

TEST(Gpu_only_known_led_addresses_are_allowed)
{
    int allowed = 0;
    for (int address = 0; address < 256; ++address) allowed += AdlLibrary::IsAllowedAddress(static_cast<uint8_t>(address));
    CHECK_EQUAL(allowed, 1);
    CHECK(AdlLibrary::IsAllowedAddress(0x62));
}
