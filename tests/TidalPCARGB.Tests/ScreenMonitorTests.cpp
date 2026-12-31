#include "FakeDevice.h"
#include "Test.h"
#include "engine/ScreenMonitor.h"

#include <atomic>
#include <cmath>

using namespace tidal;
using namespace std::chrono_literals;

namespace {

// Counts how often the program is started.
struct Screen {
    std::atomic<int> starts = 0;
    std::atomic<bool> canStart = true;
    ScreenMonitor monitor{[this](std::string& error) {
                              ++starts;
                              if (!canStart) error = "nobody is signed in";
                              return canStart.load();
                          },
                          {.stillWanted = 400ms, .missing = 200ms, .smooth = 50ms}};

    bool Send(Rgb color) { return monitor.Receive(std::vector<Rgb>(ScreenColors::kCount, color)); }
    Rgb First() { return monitor.Colors().cells[0]; }
};

} // namespace

TEST(Screen_is_only_read_when_somebody_asks)
{
    Screen screen;
    std::this_thread::sleep_for(100ms);
    CHECK_EQUAL(screen.starts.load(), 0);
    CHECK(!screen.monitor.Works());
    CHECK(!screen.Send({1, 2, 3})); // Nobody wants it, so the program ends.

    CHECK(screen.First() == kBlack);
    CHECK(screen.monitor.Works() == false);
    CHECK(WaitFor([&] { return screen.starts == 1; }));
    CHECK(screen.Send({200, 100, 50}));
    CHECK(screen.monitor.Works() == true);
    CHECK(WaitFor([&] { return screen.First() == Rgb(200, 100, 50); }));

    std::this_thread::sleep_for(600ms);
    CHECK(!screen.monitor.Works());
    CHECK(!screen.Send({200, 100, 50}));
    CHECK(screen.First() == kBlack); // Not the colors of long ago
}

TEST(Screen_program_is_started_again_when_it_is_silent)
{
    Screen screen;
    screen.canStart = false;
    CHECK(WaitFor([&] { screen.First(); return screen.starts >= 3; }));
    screen.canStart = true;
    CHECK(WaitFor([&] { screen.First(); return screen.Send({9, 9, 9}); }));
    std::this_thread::sleep_for(20ms); // A start that was under way
    const int starts = screen.starts;
    for (int i = 0; i < 50; ++i) {
        screen.First();
        screen.Send({9, 9, 9});
        std::this_thread::sleep_for(10ms);
    }
    CHECK(screen.starts <= starts + 1); // One is enough. A busy PC can hold up this test once.
}

TEST(Screen_that_cannot_be_read_keeps_the_last_colors)
{
    Screen screen;
    screen.First();
    CHECK(screen.Send({200, 100, 50}));
    CHECK(WaitFor([&] { return screen.First() == Rgb(200, 100, 50); }));
    CHECK(screen.monitor.Receive({}));
    CHECK(screen.monitor.Works() == false);
    CHECK(screen.First() == Rgb(200, 100, 50));
}

TEST(Screen_colors_change_softly)
{
    Screen screen;
    screen.First();
    CHECK(screen.Send(kWhite));
    int last = 0;
    auto lastTime = std::chrono::steady_clock::now();
    CHECK(WaitFor([&] {
        screen.Send(kWhite);
        const auto before = std::chrono::steady_clock::now();
        const int now = screen.First().r;
        const std::chrono::duration<double> passed = std::chrono::steady_clock::now() - lastTime;
        CHECK(now >= last && now - last <= (255 - last) * (1 - std::exp(-passed / 50ms)) + 2);
        last = now;
        lastTime = before;
        return now == 255;
    }));
}

TEST(Screen_is_not_wanted_any_more_after_the_end)
{
    Screen screen;
    screen.First();
    CHECK(screen.Send(kWhite));
    screen.monitor.Stop();
    CHECK(!screen.Send(kWhite));
}
