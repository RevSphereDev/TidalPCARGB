#include "devices/TemperatureSensors.h"

#include "hal/GigabyteSensors.h"
#include "hal/WindowsSensors.h"

#include <cctype>
#include <format>
#include <map>
#include <memory>

namespace tidal {

namespace {

void AddBoardSensors(std::vector<TemperatureSensor>& sensors, std::string_view boardName)
{
    TemperatureSensor cpu{.id = "cpu", .name = "CPU", .coolAt = 40, .hotAt = 80};
    std::shared_ptr<GigabyteSensors> chip;
    if (const GigabyteBoard* board = FindGigabyteBoard(boardName); board == nullptr) {
        cpu.problem = "TidalPCARGB reads the CPU temperature through the BIOS of the motherboard. So far it only knows "
                      "how to do that on the Gigabyte X570 AORUS PRO WIFI.";
    } else if (!IsElevated()) {
        cpu.problem = "The CPU temperature needs the Windows service. Right now TidalPCARGB runs as a normal program.";
    } else {
        std::string error;
        chip = GigabyteSensors::Open(board->sensors, error);
        if (!chip || !chip->Cpu()) cpu.problem = "The sensor chip of the motherboard did not answer. " + error;
    }

    const bool works = cpu.problem.empty();
    if (works) cpu.read = [chip] { return chip->Cpu(); };
    sensors.push_back(std::move(cpu));
    if (!works) return;
    sensors.push_back({.id = "chipset", .name = "Chipset", .coolAt = 45, .hotAt = 75, .read = [chip] { return chip->Chipset(); }});
    sensors.push_back({.id = "board", .name = "Motherboard", .coolAt = 30, .hotAt = 55, .read = [chip] { return chip->Board(); }});
}

void AddGraphicsCards(std::vector<TemperatureSensor>& sensors)
{
    const std::vector<GraphicsAdapter> adapters = FindGraphicsAdapters();
    for (size_t i = 0; i < adapters.size(); ++i) {
        const GraphicsAdapter& adapter = adapters[i];
        const bool onlyOne = adapters.size() == 1 || adapter.name.empty();
        sensors.push_back({.id = i == 0 ? "gpu" : std::format("gpu-{}", i + 1),
                           .name = onlyOne ? "Graphics card" : adapter.name,
                           .coolAt = 40,
                           .hotAt = 75,
                           .read = [adapter] { return ReadTemperature(adapter); }});
    }
}

// "Samsung SSD 990 PRO 2TB" -> "ssd-samsung-ssd-990-pro-2tb". The number of a drive in Windows can change.
std::string DriveId(std::string_view model)
{
    std::string id = "ssd-";
    for (const char c : model) {
        const auto letter = static_cast<unsigned char>(c);
        if (std::isalnum(letter)) {
            id += static_cast<char>(std::tolower(letter));
        } else if (id.back() != '-') {
            id += '-';
        }
    }
    return id;
}

void AddDrives(std::vector<TemperatureSensor>& sensors)
{
    std::map<std::string, int> copies;
    for (const NvmeDrive& drive : FindNvmeDrives()) {
        std::string id = DriveId(drive.model);
        std::string name = drive.model.empty() ? "SSD" : drive.model;
        if (const int copy = ++copies[id]; copy > 1) {
            id += std::format("-{}", copy);
            name += std::format(" ({})", copy);
        }
        sensors.push_back({.id = std::move(id),
                           .name = std::move(name),
                           .coolAt = 35,
                           .hotAt = 70,
                           .read = [drive] { return ReadTemperature(drive); }});
    }
}

} // namespace

std::vector<TemperatureSensor> FindTemperatureSensors(std::string_view boardName)
{
    std::vector<TemperatureSensor> sensors;
    AddBoardSensors(sensors, boardName);
    AddGraphicsCards(sensors);
    AddDrives(sensors);
    return sensors;
}

} // namespace tidal
