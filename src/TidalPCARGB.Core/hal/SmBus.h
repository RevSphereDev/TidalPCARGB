#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace tidal {

// Access to the motherboard's SMBus, where RGB memory modules live.
//
// The same bus carries the SPD chips that hold each module's timings. A stray write there can
// stop the PC from booting. So the public functions are NOT virtual: they check every address
// against an allow-list first, and a bus implementation has no way around that check.
class SmBus {
public:
    virtual ~SmBus() = default;

    // True only for addresses used by known LED controllers.
    static bool IsAllowedAddress(uint8_t address);

    // Checks whether something answers at this address.
    bool Ping(uint8_t address);

    std::optional<uint8_t> ReadByte(uint8_t address, uint8_t command);
    bool WriteByte(uint8_t address, uint8_t command, uint8_t value);
    bool WriteWord(uint8_t address, uint8_t command, uint16_t value);

    // 1 to 32 bytes.
    bool WriteBlock(uint8_t address, uint8_t command, std::span<const uint8_t> data);

protected:
    friend class SmBusLock;

    // Takes and returns the lock that all hardware tools on Windows share for this bus.
    virtual bool Acquire() = 0;
    virtual void Release() = 0;

    enum class Protocol : uint8_t { Quick = 0, ByteData = 2, WordData = 3, BlockData = 5 };

    struct Transfer {
        uint8_t address = 0;
        bool read = false;
        uint8_t command = 0;
        Protocol protocol = Protocol::Quick;
        // Byte and word values are little-endian. A block starts with its length.
        std::array<uint8_t, 33> data{};
    };

    // Runs one transfer. For reads, fills transfer.data.
    virtual bool Execute(Transfer& transfer) = 0;

private:
    bool Run(Transfer& transfer);
};

// Keeps other programs off the bus while held.
//
// An LED register write is two transfers: "select register", then "write data". Without a lock
// around both, a tool such as HWiNFO or Armoury Crate could select another register in between,
// and our data would land in the wrong place. Must be released on the thread that took it.
class SmBusLock {
public:
    explicit SmBusLock(SmBus& bus) : bus_(bus), held_(bus.Acquire()) {}
    ~SmBusLock()
    {
        if (held_) bus_.Release();
    }
    SmBusLock(const SmBusLock&) = delete;
    SmBusLock& operator=(const SmBusLock&) = delete;

    explicit operator bool() const { return held_; }

private:
    SmBus& bus_;
    bool held_;
};

} // namespace tidal
