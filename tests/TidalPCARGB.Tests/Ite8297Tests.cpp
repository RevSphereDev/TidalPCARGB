#include "Test.h"
#include "devices/Ite8297.h"

#include <algorithm>
#include <deque>

using namespace tidal;
using namespace tidal::ite8297;

namespace {

// The answer of the real X570 AORUS PRO WIFI, read on 2026-12-30.
constexpr Packet kRealReply{0x00, 0x01, 0x00, 0x01, 0x01, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 'I',  'T',  '8',  '2',
                            '9',  '7',  'B',  'X',  '-',  'G',  'B',  'X',  '5',  '7',  '0',  0x00, 0x00, 0x00, 0x00, 0x00,
                            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x01, 0x00,
                            0x00, 0x01, 0x02, 0x00, 0x00, 0x01, 0x02, 0x00, 0x00, 0x01, 0x97, 0x82, 0x00, 0x00, 0x00, 0x00};

const std::vector<OnboardZone> kZones{
    {"back-io", "Back I/O cover", 0}, {"pcie", "PCIe area", 3}, {"led-cpu", "LED_CPU", 1}, {"led-c", "LED_C", 4}};

using Sent = std::vector<Packet>;

class FakeChip final : public HidPort {
public:
    FakeChip(Sent& sent, Packet reply) : sent_(sent), reply_(reply) {}

    bool SetFeature(std::span<const uint8_t> report) override
    {
        CHECK_EQUAL(report.size(), 64u);
        CHECK_EQUAL(int{report[0]}, 0xCC);
        // Saving to flash (0x47, 0x5E) and changing the color calibration (0x33) must never happen.
        CHECK(report[1] != 0x47 && report[1] != 0x5E && report[1] != 0x33);
        Packet packet;
        std::ranges::copy(report, packet.begin());
        sent_.push_back(packet);
        return true;
    }

    bool GetFeature(std::span<uint8_t> report) override
    {
        CHECK_EQUAL(int{report[0]}, 0xCC);
        std::ranges::copy(reply_, report.begin());
        return true;
    }

private:
    Sent& sent_;
    Packet reply_;
};

Frame FrameFor(const LightingDevice& device, Rgb color)
{
    Frame frame;
    for (const ZoneInfo& zone : device.Info().zones) frame.emplace_back(zone.leds.size(), color);
    return frame;
}

std::vector<int> Commands(const Sent& sent)
{
    std::vector<int> commands;
    for (const Packet& packet : sent) commands.push_back(packet[1]);
    return commands;
}

} // namespace

TEST(Ite_reads_the_real_chip_info)
{
    const auto info = ParseChipInfo(kRealReply);
    CHECK(info.has_value());
    CHECK_EQUAL(info->product, "IT8297BX-GBX570");
    CHECK_EQUAL(info->firmware, "1.0.6.0");
    CHECK(info->stripSizeCodes == (std::array<uint8_t, 2>{0, 0}));
    CHECK(info->stripOrders[0] == ColorOrder(1, 0, 2)); // GRB
    CHECK(info->stripOrders[1] == ColorOrder(2, 1, 0)); // BGR
}

TEST(Ite_rejects_a_reply_from_something_else)
{
    CHECK(!ParseChipInfo(Packet{}));
    Packet other = kRealReply;
    other[12] = 'X';
    CHECK(!ParseChipInfo(other));

    Packet badOrder = kRealReply;
    badOrder[44] = 9;
    CHECK(ParseChipInfo(badOrder)->stripOrders[0] == ColorOrder{}); // Falls back to GRB
}

TEST(Ite_zone_packet_layout)
{
    Packet expected{};
    expected[0] = 0xCC;
    expected[1] = 0x23;  // 0x20 + zone 3
    expected[2] = 0x08;  // Bit 3
    expected[11] = 1;    // Static
    expected[12] = 0xFF; // Brightness
    expected[14] = 0x33; // Blue first
    expected[15] = 0x22;
    expected[16] = 0x11;
    CHECK(ZoneColor(3, {0x11, 0x22, 0x33}) == expected);
    CHECK(Apply(0x1B) == (Packet{0xCC, 0x28, 0x1B}));
}

TEST(Ite_strip_packets_hold_19_leds_each)
{
    const std::vector<Rgb> colors(40, Rgb{0x11, 0x22, 0x33});
    const auto packets = StripColors(1, colors, ColorOrder{.r = 1, .g = 0, .b = 2});
    CHECK_EQUAL(packets.size(), 3u);
    CHECK((packets[0][0] == 0xCC && packets[0][1] == 0x59));
    CHECK((packets[0][2] == 0 && packets[0][3] == 0 && packets[0][4] == 57));
    CHECK((packets[1][2] == 57 && packets[1][4] == 57));
    CHECK((packets[2][2] == 114 && packets[2][4] == 6));
    CHECK((packets[0][5] == 0x22 && packets[0][6] == 0x11 && packets[0][7] == 0x33)); // Green, red, blue
    CHECK((packets[2][11] == 0 && packets[0][62] == 0 && packets[0][63] == 0));       // Nothing behind the last LED

    // The position is counted in bytes and needs two of them on long strips.
    const auto longStrip = StripColors(0, std::vector<Rgb>(1024), {});
    CHECK_EQUAL(longStrip.size(), 54u);
    CHECK_EQUAL(longStrip.back()[2] + 256 * longStrip.back()[3], 53 * 57);
    CHECK_EQUAL(int{longStrip.back()[4]}, (1024 - 53 * 19) * 3);
}

TEST(Ite_strip_size_steps)
{
    for (const auto& [leds, code] : std::vector<std::pair<size_t, int>>{
             {1, 0}, {32, 0}, {33, 1}, {64, 1}, {65, 2}, {256, 2}, {257, 3}, {512, 3}, {513, 4}, {1024, 4}}) {
        CHECK_EQUAL(int{StripSizeCode(leds)}, code);
        CHECK(StripCapacity(StripSizeCode(leds)) >= leds);
    }
}

TEST(Ite_board_zones_and_take_over)
{
    Sent sent;
    const auto board = Ite8297Motherboard::Create(std::make_unique<FakeChip>(sent, kRealReply), "X570 AORUS PRO WIFI", kZones);
    CHECK(board != nullptr);
    CHECK(Commands(sent) == std::vector<int>{0x60}); // Only asked for the chip info

    std::vector<std::string> ids;
    for (const ZoneInfo& zone : board->Info().zones) ids.push_back(zone.id);
    CHECK(ids == (std::vector<std::string>{"argb-1", "argb-2", "back-io", "pcie", "led-cpu", "led-c"}));

    sent.clear();
    CHECK(board->Begin());
    // Music mode off, strip effects off, then both strips dark. The strip size is right already.
    CHECK(Commands(sent) == (std::vector<int>{0x31, 0x32, 0x58, 0x58, 0x59, 0x59}));
    CHECK_EQUAL(int{sent[1][2]}, 0x03);

    sent.clear();
    board->End();
    CHECK(sent == (Sent{Command(0x32, 0)}));
}

TEST(Ite_sends_only_what_changed)
{
    Sent sent;
    const auto board = Ite8297Motherboard::Create(std::make_unique<FakeChip>(sent, kRealReply), "X570 AORUS PRO WIFI", kZones);
    board->Begin();

    sent.clear();
    Frame frame = FrameFor(*board, {1, 2, 3});
    CHECK(board->Show(frame, true));
    CHECK(Commands(sent) == (std::vector<int>{0x58, 0x58, 0x59, 0x59, 0x20, 0x23, 0x21, 0x24, 0x28}));
    CHECK_EQUAL(int{sent.back()[2]}, 0b11011);

    sent.clear();
    CHECK(board->Show(frame, false));
    CHECK(sent.empty());

    frame[3][0] = {9, 9, 9}; // PCIe area
    CHECK(board->Show(frame, false));
    CHECK(Commands(sent) == (std::vector<int>{0x23, 0x28}));
    CHECK_EQUAL(int{sent.back()[2]}, 0b01000);
}

TEST(Ite_uses_the_color_order_of_each_header)
{
    Sent sent;
    const auto board = Ite8297Motherboard::Create(std::make_unique<FakeChip>(sent, kRealReply), "");
    board->Begin();
    sent.clear();
    board->Show(FrameFor(*board, {0x11, 0x22, 0x33}), true);
    CHECK((sent[0][5] == 0x22 && sent[0][6] == 0x11 && sent[0][7] == 0x33)); // D_LED1: GRB
    CHECK((sent[2][5] == 0x33 && sent[2][6] == 0x22 && sent[2][7] == 0x11)); // D_LED2: BGR
}

TEST(Ite_led_count_change_darkens_the_old_and_the_new_length)
{
    Sent sent;
    const auto board = Ite8297Motherboard::Create(std::make_unique<FakeChip>(sent, kRealReply), "X570 AORUS PRO WIFI", kZones);
    board->Begin();
    sent.clear();
    board->SetLedCount(1, 60); // Second header, from 32 to 60 LEDs
    CHECK(Commands(sent) == (std::vector<int>{0x59, 0x59, 0x34, 0x59, 0x59, 0x59, 0x59}));
    CHECK_EQUAL(int{sent[2][2]}, 0x10); // High half = second header, code 1 = up to 64

    sent.clear();
    board->SetLedCount(2, 60); // An onboard zone has no LED count.
    board->SetLedCount(99, 60);
    CHECK(sent.empty());
}

TEST(Ite_unknown_board_shows_all_outputs)
{
    Sent sent;
    const auto board = Ite8297Motherboard::Create(std::make_unique<FakeChip>(sent, kRealReply), "B550 SOMETHING");
    CHECK_EQUAL(board->Info().zones.size(), 7u);
    CHECK_EQUAL(board->Info().name, "B550 SOMETHING");
}
