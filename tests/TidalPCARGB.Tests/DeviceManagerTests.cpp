#include "FakeDevice.h"
#include "Test.h"
#include "engine/DeviceManager.h"

using namespace tidal;

namespace {

// A PC with one device, and what the app is told about it.
struct FakePc {
    std::shared_ptr<DeviceLog> log = std::make_shared<DeviceLog>();
    int opened = 0;
    bool answers = true;
    std::vector<OtherDevice> others;
    ScanResult found;

    explicit FakePc(Trust trust, bool askFirst = true)
    {
        found.candidates.push_back({.id = "fake", .name = "Lamp", .trust = trust, .askFirst = askFirst,
                                    .open = [this]() -> std::unique_ptr<LightingDevice> {
                                        ++opened;
                                        if (!answers) return nullptr;
                                        return std::make_unique<FakeDevice>(log);
                                    }});
        found.unlit.push_back({.name = "Mouse"});
    }
    bool Scan(LightingEngine& engine)
    {
        return ApplyScan(engine, found, [this](std::vector<OtherDevice> all) { others = std::move(all); });
    }
};

} // namespace

TEST(Scan_leaves_an_experimental_device_alone_until_the_user_turns_it_on)
{
    FakePc pc({.confirmedBy = 1});
    LightingEngine engine({});
    CHECK(pc.Scan(engine));
    CHECK_EQUAL(pc.opened, 0);
    CHECK(engine.DeviceIds().empty());
    CHECK_EQUAL(pc.others.size(), 2u);
    CHECK_EQUAL(pc.others[0].id, "fake");
    CHECK_EQUAL(pc.others[0].action, "turn-on");
    CHECK(pc.others[0].message.starts_with("So far it works for 1 user."));

    engine.EnableNewDevice("fake");
    CHECK(pc.Scan(engine));
    CHECK_EQUAL(pc.opened, 1);
    CHECK_EQUAL(engine.Status().devices[0].trust.confirmedBy, 1);
    CHECK_EQUAL(pc.others.size(), 1u); // Only the mouse

    // Turned off again: closed, and it waits as before.
    CHECK(engine.SetDeviceEnabled("fake", false));
    CHECK(pc.Scan(engine));
    CHECK(engine.DeviceIds().empty());
    CHECK(pc.log->Read(&DeviceLog::deleted));
    CHECK_EQUAL(pc.others[0].action, "turn-on");
    CHECK_EQUAL(pc.opened, 1);
}

TEST(Scan_opens_devices_that_need_no_question)
{
    Settings used; // From an older version, where every device was on.
    used.devices["fake"].enabled = true;
    struct Case {
        Trust trust;
        bool askFirst;
        Settings settings;
    };
    for (const Case& each : {Case{{.confirmedBy = 3}, true, {}}, Case{{}, false, {}}, Case{{}, true, used}}) {
        FakePc pc(each.trust, each.askFirst);
        LightingEngine engine(each.settings);
        CHECK(pc.Scan(engine));
        CHECK_EQUAL(engine.DeviceIds().size(), 1u);
        CHECK(pc.Scan(engine));
        CHECK_EQUAL(pc.opened, 1); // Not twice
    }
}

TEST(Scan_keeps_a_confirmed_device_that_is_turned_off)
{
    FakePc pc({.confirmedBy = 3});
    LightingEngine engine({});
    CHECK(pc.Scan(engine));
    CHECK(engine.SetDeviceEnabled("fake", false));
    CHECK(pc.Scan(engine));
    CHECK_EQUAL(engine.DeviceIds().size(), 1u);
}

TEST(Scan_shows_a_reported_problem_and_asks_again)
{
    FakePc pc({.confirmedBy = 9, .problem = "One light stays dark."});
    LightingEngine engine({});
    CHECK(pc.Scan(engine));
    CHECK_EQUAL(pc.opened, 0);
    CHECK(pc.others[0].message.starts_with("A user reported a problem: One light stays dark."));
}

TEST(Scan_tells_when_a_device_does_not_answer)
{
    FakePc pc({.confirmedBy = 3});
    pc.answers = false;
    LightingEngine engine({});
    CHECK(!pc.Scan(engine));
    CHECK_EQUAL(pc.others.size(), 2u);
    CHECK_EQUAL(pc.others[1].title, "This device does not answer");

    pc.answers = true;
    CHECK(pc.Scan(engine));
    CHECK_EQUAL(pc.others.size(), 1u);

    pc.found.candidates.clear(); // Unplugged
    CHECK(pc.Scan(engine));
    CHECK(engine.DeviceIds().empty());
}
