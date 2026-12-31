#include "Test.h"
#include "devices/GigabyteGpu.h"

#include <algorithm>

using namespace tidal;

namespace {

using Written = std::vector<std::vector<uint8_t>>;

class FakeI2c final : public I2cPort {
public:
    FakeI2c(Written& written, uint8_t answer) : written_(written), answer_(answer) {}
    bool Write(std::span<const uint8_t> data) override
    {
        CHECK_EQUAL(data.size(), 8u);
        CHECK(data[0] != 0xAA); // Save to flash
        if (justRead_) { // The real chip does this too.
            justRead_ = false;
            return false;
        }
        written_.emplace_back(data.begin(), data.end());
        return true;
    }
    bool Read(std::span<uint8_t> data) override
    {
        CHECK(data.size() <= 4);
        std::ranges::fill(data, uint8_t{0});
        data[0] = answer_;
        justRead_ = true;
        return true;
    }

private:
    Written& written_;
    uint8_t answer_;
    bool justRead_ = false;
};

const gigabytegpu::Model kThisCard{.vendorId = 0x1002, .deviceId = 0x747E, .subVendorId = 0x1458, .subDeviceId = 0x2414,
                                   .address = 0x62, .name = "Test card"};

} // namespace

TEST(Gpu_does_not_open_when_another_chip_answers)
{
    Written written;
    CHECK(GigabyteGpu::Create(std::make_unique<FakeI2c>(written, uint8_t{0xFF}), kThisCard, "gpu") == nullptr);
    CHECK_EQUAL(written.size(), 1u); // Only the question
}

TEST(Gpu_sets_all_four_chip_zones)
{
    Written written;
    const auto gpu = GigabyteGpu::Create(std::make_unique<FakeI2c>(written, uint8_t{0xAB}), kThisCard, "gpu");
    CHECK(gpu != nullptr);
    CHECK(gpu->Begin());
    written.clear();

    CHECK(gpu->Show({{{0x11, 0x22, 0x33}}}, false));
    const Written expected{
        {0x88, 1, 2, 0x63, 0, 1, 0, 0}, {0xB0, 1, 0x11, 0x22, 0x33, 0x11, 0x22, 0x33},
        {0x88, 1, 2, 0x63, 0, 2, 0, 0}, {0xB0, 1, 0x11, 0x22, 0x33, 0x11, 0x22, 0x33},
        {0x88, 1, 2, 0x63, 0, 3, 0, 0}, {0xB1, 1, 0x11, 0x22, 0x33, 0, 0, 0},
        {0x88, 1, 2, 0x63, 0, 4, 0, 0}, {0x40, 0x11, 0x22, 0x33, 4, 0, 0, 0},
    };
    CHECK(written == expected);

    written.clear();
    CHECK(gpu->Show({{{0x11, 0x22, 0x33}}}, false));
    CHECK(written.empty());
    CHECK(gpu->Show({{{0x11, 0x22, 0x33}}}, true));
    CHECK_EQUAL(written.size(), 8u);
}
