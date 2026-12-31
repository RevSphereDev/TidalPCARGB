#include "Test.h"
#include "hal/SystemInfo.h"

using namespace tidal;

namespace {

void Append(std::vector<uint8_t>& table, uint8_t type, std::vector<uint8_t> fields, const std::vector<std::string>& texts)
{
    table.push_back(type);
    table.push_back(static_cast<uint8_t>(fields.size() + 4));
    table.push_back(0);
    table.push_back(0);
    table.insert(table.end(), fields.begin(), fields.end());
    for (const std::string& text : texts) {
        table.insert(table.end(), text.begin(), text.end());
        table.push_back(0);
    }
    if (texts.empty()) table.push_back(0);
    table.push_back(0);
}

// Fields of a memory slot. Text 1 is the slot name, text 2 the part number.
std::vector<uint8_t> MemoryFields(uint16_t size)
{
    std::vector<uint8_t> fields(0x24);
    fields[0x0C - 4] = static_cast<uint8_t>(size & 0xFF);
    fields[0x0D - 4] = static_cast<uint8_t>(size >> 8);
    fields[0x10 - 4] = 1;
    fields[0x1A - 4] = 2;
    return fields;
}

} // namespace

TEST(Smbios_gives_board_and_memory)
{
    std::vector<uint8_t> table;
    Append(table, 0, {0, 0, 0}, {});
    Append(table, 2, {1, 2, 3, 0}, {"Gigabyte Technology Co., Ltd.", "X570 AORUS PRO WIFI", "x.x"});
    Append(table, 17, MemoryFields(16384), {"DIMM 0", "F4-3600C18-16GTZR   "});
    Append(table, 17, MemoryFields(0), {"DIMM 1", "Unknown"}); // Empty slot
    Append(table, 127, {}, {});
    Append(table, 17, MemoryFields(16384), {"DIMM 2", "after the end"});

    const SystemInfo info = ParseSmbios(table);
    CHECK_EQUAL(info.boardVendor, "Gigabyte Technology Co., Ltd.");
    CHECK_EQUAL(info.boardName, "X570 AORUS PRO WIFI");
    CHECK_EQUAL(info.memory.size(), 1u);
    CHECK_EQUAL(info.memory[0].slot, "DIMM 0");
    CHECK_EQUAL(info.memory[0].partNumber, "F4-3600C18-16GTZR");
}

TEST(Smbios_survives_cut_off_tables)
{
    std::vector<uint8_t> table;
    Append(table, 2, {1, 2, 3, 0}, {"Vendor", "Board"});
    Append(table, 17, MemoryFields(16384), {"DIMM 0", "PART"});
    for (size_t size = 0; size <= table.size(); ++size) {
        // A copy of the exact size, so that a debug build notices any read past the end.
        const std::vector<uint8_t> part(table.begin(), table.begin() + static_cast<ptrdiff_t>(size));
        ParseSmbios(part);
    }
    ParseSmbios(std::vector<uint8_t>(64, 0xFF));
    ParseSmbios(std::vector<uint8_t>(64, 0x00));
}
