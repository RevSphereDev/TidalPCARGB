#include "hal/SmBus.h"

#include "common/Log.h"

#include <algorithm>

namespace tidal {

bool SmBus::IsAllowedAddress(uint8_t address)
{
    // ENE memory controllers start at 0x77 and are then moved to one of these addresses.
    // Deliberately absent: 0x18-0x1F (temperature), 0x30-0x37 (SPD protect and page select)
    // and 0x50-0x57 (SPD data).
    return (address >= 0x70 && address <= 0x77) || (address >= 0x39 && address <= 0x3D);
}

bool SmBus::Run(Transfer& transfer)
{
    if (!IsAllowedAddress(transfer.address)) {
        LogError("Blocked SMBus access to address 0x{:02X}: not on the allow-list", transfer.address);
        return false;
    }
    return Execute(transfer);
}

bool SmBus::Ping(uint8_t address)
{
    Transfer transfer{.address = address, .protocol = Protocol::Quick};
    return Run(transfer);
}

std::optional<uint8_t> SmBus::ReadByte(uint8_t address, uint8_t command)
{
    Transfer transfer{.address = address, .read = true, .command = command, .protocol = Protocol::ByteData};
    if (!Run(transfer)) return std::nullopt;
    return transfer.data[0];
}

bool SmBus::WriteByte(uint8_t address, uint8_t command, uint8_t value)
{
    Transfer transfer{.address = address, .command = command, .protocol = Protocol::ByteData};
    transfer.data[0] = value;
    return Run(transfer);
}

bool SmBus::WriteWord(uint8_t address, uint8_t command, uint16_t value)
{
    Transfer transfer{.address = address, .command = command, .protocol = Protocol::WordData};
    transfer.data[0] = static_cast<uint8_t>(value & 0xFF);
    transfer.data[1] = static_cast<uint8_t>(value >> 8);
    return Run(transfer);
}

bool SmBus::WriteBlock(uint8_t address, uint8_t command, std::span<const uint8_t> data)
{
    if (data.empty() || data.size() > 32) return false;
    Transfer transfer{.address = address, .command = command, .protocol = Protocol::BlockData};
    transfer.data[0] = static_cast<uint8_t>(data.size());
    std::ranges::copy(data, transfer.data.begin() + 1);
    return Run(transfer);
}

} // namespace tidal
