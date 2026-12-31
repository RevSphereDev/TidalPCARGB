#include "FakeDevice.h"
#include "Test.h"
#include "engine/TemperatureMonitor.h"

#include <atomic>
#include <cmath>

using namespace tidal;
using namespace std::chrono_literals;

namespace {

// A PC with two sensors.
struct Pc {
    std::atomic<double> cpu = 50;
    std::atomic<bool> works = true;
    std::atomic<bool> hasSsd = true;
    std::atomic<int> cpuReads = 0;
    std::atomic<int> ssdReads = 0;
    std::atomic<int> searches = 0;
    std::atomic<int> changes = 0;
    TemperatureMonitor monitor{[this] { return Find(); }, [this] { ++changes; },
                               {.measure = 100ms, .smooth = 150ms, .stillWanted = 500ms, .searchPause = 100ms}};

    std::vector<TemperatureSensor> Find()
    {
        ++searches;
        std::vector<TemperatureSensor> sensors;
        sensors.push_back({.id = "cpu", .name = "CPU", .coolAt = 41, .hotAt = 82, .read = [this]() -> std::optional<double> {
                               ++cpuReads;
                               return works ? std::optional(cpu.load()) : std::nullopt;
                           }});
        if (hasSsd) {
            sensors.push_back({.id = "ssd", .name = "SSD", .problem = "Too old", .read = [this] {
                                   ++ssdReads;
                                   return std::optional(33.0);
                               }});
        }
        return sensors;
    }
};

} // namespace

TEST(Temperatures_are_only_measured_when_somebody_asks)
{
    Pc pc;
    std::this_thread::sleep_for(100ms);
    CHECK_EQUAL(pc.searches.load(), 0);

    CHECK(!pc.monitor.Temperature("cpu")); // Not known yet, and it does not wait.
    CHECK(WaitFor([&] { return pc.monitor.Temperature("cpu") == 50; }));
    CHECK(pc.monitor.Readings() == (std::map<std::string, double>{{"cpu", 50}}));
    CHECK_EQUAL(pc.ssdReads.load(), 0);

    CHECK(WaitFor([&] { return pc.monitor.Temperature("ssd") == 33; }));
    std::this_thread::sleep_for(800ms);
    const int reads = pc.cpuReads;
    CHECK(reads >= 3 && reads <= 9); // Every 100 ms, until nobody has asked for 500 ms
    CHECK(pc.monitor.Readings().empty());
    std::this_thread::sleep_for(300ms);
    CHECK_EQUAL(pc.cpuReads.load(), reads);
}

TEST(Temperature_of_another_sensor_does_not_wait_for_the_next_round)
{
    std::atomic<int> reads = 0;
    const auto find = [&] {
        const auto read = [&] { return std::optional<double>(++reads); };
        return std::vector<TemperatureSensor>{{.id = "a", .read = read}, {.id = "b", .read = read}};
    };
    TemperatureMonitor monitor(find, {}, {.measure = 1h});
    CHECK(WaitFor([&] { return monitor.Temperature("a").has_value(); }));
    CHECK(WaitFor([&] { return monitor.Temperature("b").has_value(); }));
}

TEST(Temperatures_change_softly)
{
    Pc pc;
    CHECK(WaitFor([&] { return pc.monitor.Temperature("cpu") == 50; }));
    pc.cpu = 90;
    double last = 50;
    auto lastTime = std::chrono::steady_clock::now();
    CHECK(WaitFor([&] {
        const auto before = std::chrono::steady_clock::now();
        const double now = pc.monitor.Temperature("cpu").value_or(0);
        CHECK(now >= last - 1e-9 && now <= 90); // Rounding
        // How far it may go depends on the time that really passed, because a busy PC can hold up this test.
        const std::chrono::duration<double> passed = std::chrono::steady_clock::now() - lastTime;
        CHECK(now - last <= (90 - last) * (1 - std::exp(-passed / 150ms)) + 0.001);
        last = now;
        lastTime = before;
        return now > 80;
    }));
}

TEST(Temperature_is_unknown_when_the_sensor_stops_answering)
{
    Pc pc;
    CHECK(WaitFor([&] { return pc.monitor.Temperature("cpu") == 50; }));
    pc.works = false;
    const int reads = pc.cpuReads;
    CHECK(WaitFor([&] { return pc.cpuReads > reads; }));
    CHECK(pc.monitor.Temperature("cpu") == 50); // Once is no reason to worry.
    CHECK(WaitFor([&] { return !pc.monitor.Temperature("cpu"); }));
    CHECK(pc.cpuReads >= reads + 5);
    CHECK(pc.monitor.Readings().empty());
    const int searches = pc.searches;
    pc.works = true;
    CHECK(WaitFor([&] { return pc.monitor.Temperature("cpu") == 50; }));
    CHECK(pc.searches > searches); // It also looked for the sensor again.
}

TEST(Temperature_sensors_can_come_later)
{
    Pc pc;
    pc.hasSsd = false;
    const std::vector<SensorInfo> first = pc.monitor.Sensors(); // Waits for the first search.
    CHECK_EQUAL(first.size(), 1u);
    CHECK(first[0] == SensorInfo{.id = "cpu", .name = "CPU", .coolAt = 41, .hotAt = 82});
    CHECK(WaitFor([&] { return pc.changes == 1; }));

    CHECK(!pc.monitor.Temperature("ssd"));
    pc.hasSsd = true;
    CHECK(WaitFor([&] { return pc.monitor.Temperature("ssd") == 33; }));
    CHECK(WaitFor([&] { return pc.changes == 2; }));
    CHECK_EQUAL(pc.monitor.Sensors().at(1).problem, "Too old");
    std::this_thread::sleep_for(200ms);
    pc.monitor.Sensors(); // Looks again, but nothing is new.
    std::this_thread::sleep_for(200ms);
    CHECK_EQUAL(pc.changes.load(), 2);
}
