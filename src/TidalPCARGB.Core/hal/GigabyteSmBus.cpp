#include "hal/GigabyteSmBus.h"

#include <algorithm>
#include <vector>

namespace tidal {

namespace {

enum Function : uint32_t { kQuickWrite = 98, kWriteByte = 103, kReadByte = 104, kWriteWord = 105, kWriteBlock = 107 };

constexpr uint8_t kMemoryBus = 2; // The BIOS lists all four memory slots on this one.

} // namespace

std::unique_ptr<GigabyteSmBus> GigabyteSmBus::Open(std::string& error)
{
    auto bios = BiosFunctions::Open(error);
    if (!bios) return nullptr;
    UniqueHandle mutex = OpenSharedLock(L"Global\\Access_SMBUS.HTP.Method", error);
    if (!mutex) return nullptr;
    return std::make_unique<GigabyteSmBus>(std::move(bios), std::move(mutex));
}

GigabyteSmBus::GigabyteSmBus(std::unique_ptr<BiosFunctions> bios, UniqueHandle mutex)
    : bios_(std::move(bios)), mutex_(std::move(mutex))
{
}

bool GigabyteSmBus::Acquire()
{
    return TakeSharedLock(mutex_.get());
}

void GigabyteSmBus::Release()
{
    ::ReleaseMutex(mutex_.get());
}

bool GigabyteSmBus::Execute(Transfer& transfer)
{
    // The BIOS takes the address as it goes over the wire: one bit to the left, to make room for "read or write".
    const auto address = static_cast<uint8_t>(transfer.address << 1);
    const auto& data = transfer.data;
    std::vector<uint8_t> input{kMemoryBus, address, transfer.command};
    uint32_t function = 0;

    if (transfer.read) {
        if (transfer.protocol != Protocol::ByteData) return false; // Not needed so far
        function = kReadByte;
    } else {
        switch (transfer.protocol) {
        case Protocol::Quick:
            function = kQuickWrite;
            break;
        case Protocol::ByteData:
            function = kWriteByte;
            input.push_back(data[0]);
            break;
        case Protocol::WordData:
            function = kWriteWord;
            input.insert(input.end(), {0, data[0], data[1]}); // A word starts at an even place, so skip one byte.
            break;
        case Protocol::BlockData:
            function = kWriteBlock;
            input.insert(input.end(), {data[0], 0, 0, 0}); // The length, as a 32-bit number
            input.insert(input.end(), data.begin() + 1, data.begin() + 1 + data[0]);
            break;
        }
    }
    input.resize(std::max(input.size(), BiosFunctions::kShortestInput));

    const std::optional<uint32_t> answer = bios_->Call(function, input);
    if (!answer) return false;
    if (!transfer.read) return *answer == 1;

    if (*answer > 0xFF) return false; // 0xFFFF: no chip answered
    transfer.data[0] = static_cast<uint8_t>(*answer);
    return true;
}

} // namespace tidal
