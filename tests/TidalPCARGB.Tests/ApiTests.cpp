#include "FakeDevice.h"
#include "FakeScripts.h"
#include "FakeSignals.h"
#include "Test.h"
#include "engine/SettingsJson.h"
#include "ipc/Api.h"

#include <atomic>
#include <random>

using namespace tidal;
using nlohmann::json;

namespace {

class FakeDirectory final : public DeviceDirectory {
public:
    std::vector<OtherDevice> Others() const override
    {
        return {{.name = "Mouse", .kind = DeviceKind::Mouse, .title = "T", .message = "M", .action = "A", .id = "I"}};
    }
    std::vector<std::string> Rivals() const override { return {"Other RGB program"}; }
    void RequestScan() override { ++scans; }
    bool TurnOn(std::string_view id) override { return id == "waiting"; }
    std::atomic<int> scans = 0;
};

struct Setup {
    std::shared_ptr<DeviceLog> log = std::make_shared<DeviceLog>();
    LightingEngine engine{Settings{}};
    FakeDirectory directory;
    FakeSignals signals;
    FakeScripts scripts;
    std::atomic<int> stops = 0;
    Api api{engine, directory, signals, scripts, [this] { ++stops; }};

    Setup() { engine.AddDevice(std::make_unique<FakeDevice>(log), {.confirmedBy = 2}); }

    json Call(const char* method, json params = json::object())
    {
        return ParseJson(api.OnMessage(1, DumpJson({{"id", 7}, {"method", method}, {"params", std::move(params)}})));
    }
};

void SendRandomMessages(uint32_t seed)
{
    Setup setup;
    std::mt19937 random(seed);
    const std::string valid = R"({"id":1,"method":"setZone","params":{"device":"*","zone":"*","light":)"
                              R"({"effect":"custom","custom":"FF00FF","speed":5,"follow":"cpu","coolAt":30}}})";
    for (int i = 0; i < 10'000; ++i) {
        std::string message = valid;
        for (unsigned changes = random() % 6; changes > 0; --changes) {
            message[random() % message.size()] = static_cast<char>(random());
        }
        if (random() % 4 == 0) message.resize(random() % message.size());
        CHECK(ParseJson(setup.api.OnMessage(1, message)).is_object());
    }
}

} // namespace

TEST(Api_hello_and_state)
{
    Setup setup;
    const json hello = setup.Call("hello");
    CHECK_EQUAL(hello["id"].get<int>(), 7);
    CHECK_EQUAL(hello["result"]["protocol"].get<int>(), 3);
    CHECK(!hello["result"]["service"].get<bool>());

    const json state = setup.Call("getState")["result"];
    CHECK(state["on"].get<bool>());
    CHECK_EQUAL(state["devices"].size(), 1u);
    CHECK(!state["devices"][0]["confirmed"].get<bool>());
    CHECK_EQUAL(state["devices"][0]["confirmedBy"].get<int>(), 2);
    CHECK_EQUAL(state["devices"][0]["problem"].get<std::string>(), "");
    const json& zone = state["devices"][0]["zones"][0];
    CHECK_EQUAL(zone["id"].get<std::string>(), "strip");
    CHECK_EQUAL(zone["leds"].size(), 10u);
    CHECK_EQUAL(zone["maxLeds"].get<int>(), 100);
    CHECK_EQUAL(zone["light"]["effect"].get<std::string>(), "tide");
    CHECK_EQUAL(zone["light"]["follow"].get<std::string>(), "");
    CHECK_EQUAL(zone["light"]["scale"].size(), 3u);
    CHECK_EQUAL(state["effects"].size(), AllEffects().size() + 2);
    const json& script = state["effects"][AllEffects().size()];
    CHECK_EQUAL(script["id"].get<std::string>(), "script:broken");
    CHECK_EQUAL(script["problem"].get<std::string>(), "Too bad");
    CHECK_EQUAL(state["effects"].back()["preview"].get<std::string>(), "010203FF0000");
    CHECK_EQUAL(state["effects"].back()["author"].get<std::string>(), "Somebody");
    CHECK_EQUAL(state["effectsFolder"].get<std::string>(), "C:\\Effects");
    for (const json& effect : state["effects"]) {
        CHECK_EQUAL(effect["sound"].get<bool>(), effect["id"] == "bars" || effect["id"] == "pulse");
        CHECK_EQUAL(effect["screen"].get<bool>(), effect["id"] == "screen");
    }
    CHECK_EQUAL(state["sensors"].size(), 2u);
    CHECK(state["sensors"][0] == json({{"id", "cpu"}, {"name", "CPU"}, {"coolAt", 40}, {"hotAt", 80}, {"problem", "Too shy"}}));
    CHECK_EQUAL(state["others"][0]["name"].get<std::string>(), "Mouse");
    CHECK_EQUAL(state["others"][0]["kind"].get<std::string>(), "mouse");
    CHECK_EQUAL(state["others"][0]["action"].get<std::string>(), "A");
    CHECK_EQUAL(state["others"][0]["id"].get<std::string>(), "I");
    CHECK_EQUAL(state["rivals"][0].get<std::string>(), "Other RGB program");
}

TEST(Api_changes_only_the_given_fields)
{
    Setup setup;
    const json reply = setup.Call("setZone", {{"device", "fake"},
                                              {"zone", "strip"},
                                              {"light", {{"effect", "static"}, {"colors", {"#010203"}}}}});
    CHECK(reply.contains("result"));
    const ZoneSettings light = setup.engine.CurrentSettings().devices["fake"].zones["strip"].light;
    CHECK(light.effect == EffectId::Static);
    CHECK(light.colors == std::vector<Rgb>{{1, 2, 3}});
    CHECK_EQUAL(light.speed, ZoneSettings{}.speed);

    setup.Call("setZone", {{"device", "*"}, {"zone", "*"}, {"light", {{"speed", 77}}}});
    const Settings settings = setup.engine.CurrentSettings();
    CHECK_EQUAL(settings.devices.at("fake").zones.at("strip").light.speed, 77);
    CHECK_EQUAL(settings.devices.at("fake").zones.at("light").light.speed, 77);
    CHECK(settings.devices.at("fake").zones.at("strip").light.effect == EffectId::Static);
}

TEST(Api_lets_lights_follow_a_temperature)
{
    Setup setup;
    const json light = {{"follow", "gpu"}, {"scale", {"#000001", "#000002", "#000003"}}, {"coolAt", 35}, {"hotAt", 65}};
    CHECK(setup.Call("setZone", {{"device", "fake"}, {"zone", "strip"}, {"light", light}}).contains("result"));
    const ZoneSettings changed = setup.engine.CurrentSettings().devices["fake"].zones["strip"].light;
    CHECK(changed == (ZoneSettings{.follow = "gpu", .scale = {{{0, 0, 1}, {0, 0, 2}, {0, 0, 3}}}, .coolAt = 35, .hotAt = 65}));
    setup.Call("setZone", {{"device", "fake"}, {"zone", "strip"}, {"light", {{"follow", ""}}}});
    CHECK(setup.engine.CurrentSettings().devices["fake"].zones["strip"].light.follow.empty());
}

TEST(Api_takes_the_colors_of_the_screen)
{
    Setup setup;
    std::string colors(6 * ScreenColors::kCount, '0');
    colors.replace(0, 6, "0A0B0C");
    CHECK(setup.Call("screen", {{"colors", colors}})["result"]["wanted"].get<bool>());
    CHECK(setup.signals.Screen().cells[0] == Rgb(10, 11, 12));
    CHECK(!setup.Call("screen", {{"colors", ""}})["result"]["wanted"].get<bool>()); // That is how the fake answers.

    CHECK(setup.Call("screen").contains("error"));
    CHECK(setup.Call("screen", {{"colors", 5}}).contains("error"));
    CHECK(setup.Call("screen", {{"colors", colors + "000000"}}).contains("error"));
    CHECK(setup.Call("screen", {{"colors", colors.substr(1)}}).contains("error"));
    colors[8] = 'x';
    CHECK(setup.Call("screen", {{"colors", colors}}).contains("error"));
}

TEST(Api_other_methods)
{
    Setup setup;
    CHECK(setup.Call("setLedCount", {{"device", "fake"}, {"zone", "strip"}, {"count", 33}}).contains("result"));
    CHECK_EQUAL(setup.engine.Status().devices[0].info.zones[0].leds.size(), 33u);
    CHECK(setup.Call("setDeviceEnabled", {{"device", "fake"}, {"enabled", false}}).contains("result"));
    CHECK(!setup.engine.Status().devices[0].enabled);
    CHECK_EQUAL(setup.directory.scans.load(), 1); // Closes it if it is experimental
    CHECK(setup.Call("setDeviceEnabled", {{"device", "waiting"}, {"enabled", true}}).contains("result"));
    CHECK(setup.Call("setDeviceEnabled", {{"device", "waiting"}, {"enabled", false}}).contains("error"));
    CHECK(setup.Call("setDeviceEnabled", {{"device", "nope"}, {"enabled", true}}).contains("error"));
    CHECK(setup.Call("setMaster", {{"on", false}, {"brightness", 30}}).contains("result"));
    CHECK(!setup.engine.Status().on);
    CHECK_EQUAL(setup.engine.Status().brightness, 30);
    CHECK(setup.Call("identify", {{"device", "fake"}, {"zone", "light"}}).contains("result"));

    CHECK(setup.Call("rescan").contains("result"));
    CHECK_EQUAL(setup.directory.scans.load(), 2);
    CHECK(setup.Call("setMemoryEnabled", {{"enabled", true}}).contains("result"));
    CHECK(setup.engine.CurrentSettings().memoryEnabled);
    CHECK_EQUAL(setup.directory.scans.load(), 3);

    for (const char* show : {"#FF0000", "moving"}) {
        CHECK(setup.Call("testLight", {{"device", "fake"}, {"show", show}}).contains("result"));
    }
    CHECK(setup.Call("testLight", {{"device", "fake"}, {"show", "blink"}, {"zone", "light"}}).contains("result"));
    CHECK(setup.Call("endTest", {{"device", "fake"}}).contains("result"));
}

TEST(Api_only_a_normal_program_can_be_stopped_by_a_client)
{
    Setup setup;
    CHECK(setup.Call("stop").contains("result"));
    CHECK_EQUAL(setup.stops.load(), 1);

    Api service(setup.engine, setup.directory, setup.signals, setup.scripts, {});
    CHECK(ParseJson(service.OnMessage(1, R"({"method":"stop"})")).contains("error"));
    CHECK(ParseJson(service.OnMessage(1, R"({"method":"hello"})"))["result"]["service"].get<bool>());
}

TEST(Api_answers_bad_requests_with_an_error)
{
    Setup setup;
    const auto fails = [&](std::string_view message) {
        const json reply = ParseJson(setup.api.OnMessage(1, message));
        return reply.is_object() && reply.contains("error") && !reply.contains("result");
    };
    for (const char* bad : {
             "", "x", "[]", "5", "null", "{}", R"({"method":5})", R"({"method":"explode"})",
             R"({"id":{},"method":"setZone"})",
             R"({"method":"setZone","params":[]})",
             R"({"method":"setZone","params":{"device":"fake","zone":"strip"}})",
             R"({"method":"setZone","params":{"device":"fake","zone":7,"light":{}}})",
             R"({"method":"setZone","params":{"device":"nope","zone":"strip","light":{}}})",
             R"({"method":"setLedCount","params":{"device":"fake","zone":"strip","count":"many"}})",
             R"({"method":"setLedCount","params":{"device":"fake","zone":"strip","count":1e99}})",
             R"({"method":"setMaster","params":{"on":1,"brightness":5}})",
             R"({"method":"setMemoryEnabled","params":{"enabled":"true"}})",
             R"({"method":"identify","params":{"device":"fake","zone":"nope"}})",
             R"({"method":"testLight","params":{"device":"fake"}})",
             R"({"method":"testLight","params":{"device":"fake","show":"dance"}})",
             R"({"method":"testLight","params":{"device":"fake","show":"blink"}})",
             R"({"method":"testLight","params":{"device":"nope","show":"moving"}})",
             R"({"method":"endTest","params":{"device":"nope"}})",
         }) {
        if (!fails(bad)) Fail(__FILE__, __LINE__, std::format("Accepted: {}", bad));
    }
    CHECK(!setup.engine.CurrentSettings().memoryEnabled);
    CHECK(!fails(R"({"method":"setZone","params":{"device":"fake","zone":"strip","light":"red"}})")); // Changes nothing
}

// Split in two, so that they can run side by side.
TEST(Api_survives_random_messages)
{
    SendRandomMessages(12345);
}

TEST(Api_survives_other_random_messages)
{
    SendRandomMessages(67890);
}
