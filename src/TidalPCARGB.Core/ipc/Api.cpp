#include "ipc/Api.h"

#include "common/Log.h"
#include "engine/SettingsJson.h"

#include <optional>

namespace tidal {

namespace {

using nlohmann::json;

constexpr std::chrono::milliseconds kPreviewFrameTime{50};
constexpr std::chrono::seconds kIdentifyTime{4};
constexpr std::chrono::seconds kTestTime{10}; // The client asks again before that, for as long as the test runs.

// Thrown by the request handlers below. The text is sent to the client.
struct RequestError {
    std::string message;
};

const json& Parameter(const json& params, const char* key)
{
    const auto found = params.find(key);
    if (found == params.end()) throw RequestError{std::string("Missing parameter: ") + key};
    return *found;
}

const std::string& TextParameter(const json& params, const char* key)
{
    const json& value = Parameter(params, key);
    if (!value.is_string()) throw RequestError{std::string("Must be a text: ") + key};
    return value.get_ref<const std::string&>();
}

bool BoolParameter(const json& params, const char* key)
{
    const json& value = Parameter(params, key);
    if (!value.is_boolean()) throw RequestError{std::string("Must be true or false: ") + key};
    return value.get<bool>();
}

int IntParameter(const json& params, const char* key)
{
    const json& value = Parameter(params, key);
    // Through double, because converting a huge number straight to int is undefined.
    const double number = value.is_number() ? value.get<double>() : 1e9;
    if (!(number >= -1e6 && number <= 1e6)) throw RequestError{std::string("Must be a sensible number: ") + key};
    return static_cast<int>(number);
}

void Require(bool found)
{
    if (!found) throw RequestError{"No such device or zone"};
}

TestPattern TestParameter(const json& params)
{
    const std::string& show = TextParameter(params, "show");
    if (show == "moving") return {.kind = TestPattern::Kind::Moving};
    if (show == "blink") return {.kind = TestPattern::Kind::Blink, .zone = TextParameter(params, "zone")};
    if (const auto color = ParseHex(show)) return {.color = *color};
    throw RequestError{"Not something to show: " + show};
}

// 6 characters per cell, or an empty text when the screen cannot be read.
std::vector<Rgb> ScreenParameter(const json& params)
{
    const std::string& text = TextParameter(params, "colors");
    std::vector<Rgb> colors;
    if (text.empty()) return colors;
    if (text.size() != 6 * ScreenColors::kCount) throw RequestError{"Not the right number of colors"};
    for (size_t i = 0; i < text.size(); i += 6) {
        const auto color = ParseHex(std::string_view(text).substr(i, 6));
        if (!color) throw RequestError{"Not a color"};
        colors.push_back(*color);
    }
    return colors;
}

const char* KindName(DeviceKind kind)
{
    switch (kind) {
    case DeviceKind::Motherboard: return "motherboard";
    case DeviceKind::Keyboard: return "keyboard";
    case DeviceKind::Mouse: return "mouse";
    case DeviceKind::Memory: return "memory";
    case DeviceKind::GraphicsCard: return "graphicsCard";
    default: return "other";
    }
}

json LedToJson(const LedInfo& led)
{
    json result{{"x", led.x}, {"y", led.y}, {"width", led.width}, {"height", led.height}};
    if (!led.name.empty()) result["name"] = led.name;
    return result;
}

json DeviceToJson(const DeviceStatus& device)
{
    json zones = json::array();
    for (size_t i = 0; i < device.info.zones.size(); ++i) {
        const ZoneInfo& zone = device.info.zones[i];
        json leds = json::array();
        for (const LedInfo& led : zone.leds) leds.push_back(LedToJson(led));
        zones.push_back({{"id", zone.id},
                         {"name", zone.name},
                         {"maxLeds", zone.maxLeds},
                         {"leds", std::move(leds)},
                         {"light", ToJson(device.lights[i])}});
    }
    return {{"id", device.info.id},
            {"name", device.info.name},
            {"vendor", device.info.vendor},
            {"kind", KindName(device.info.kind)},
            {"connection", device.info.connection},
            {"details", device.info.details},
            {"enabled", device.enabled},
            {"responding", device.responding},
            {"confirmed", IsConfirmed(device.info.kind, device.trust)},
            {"confirmedBy", device.trust.confirmedBy},
            {"problem", device.trust.problem},
            {"zones", std::move(zones)}};
}

// 6 characters per LED
std::string ColorsToText(const std::vector<Rgb>& colors)
{
    constexpr char kDigits[] = "0123456789ABCDEF";
    std::string text;
    text.reserve(colors.size() * 6);
    for (const Rgb color : colors) {
        for (const uint8_t channel : {color.r, color.g, color.b}) {
            text += kDigits[channel >> 4];
            text += kDigits[channel & 0x0F];
        }
    }
    return text;
}

json EffectsToJson(const ScriptEffects& scripts)
{
    json effects = json::array();
    for (const EffectInfo& effect : AllEffects()) {
        effects.push_back({{"id", effect.key},
                           {"name", effect.name},
                           {"colors", effect.colors},
                           {"animated", effect.animated},
                           {"directional", effect.directional},
                           {"sound", effect.sound},
                           {"screen", effect.screen}});
    }
    for (const ScriptInfo& script : scripts.List()) {
        effects.push_back({{"id", std::string(kScriptPrefix) + script.id},
                           {"name", script.name},
                           {"author", script.author},
                           {"colors", script.colors},
                           {"animated", script.animated},
                           {"directional", script.directional},
                           {"sound", script.sound},
                           {"screen", script.screen},
                           {"preview", ColorsToText(script.preview)},
                           {"problem", script.problem}});
    }
    return effects;
}

json StateToJson(const LightingEngine& engine, const DeviceDirectory& directory, Signals& signals,
                 const ScriptEffects& scripts)
{
    const EngineStatus status = engine.Status();
    json devices = json::array();
    for (const DeviceStatus& device : status.devices) devices.push_back(DeviceToJson(device));

    json others = json::array();
    for (const OtherDevice& device : directory.Others()) {
        others.push_back({{"name", device.name},
                          {"kind", KindName(device.kind)},
                          {"title", device.title},
                          {"message", device.message},
                          {"action", device.action},
                          {"id", device.id}});
    }

    json sensors = json::array();
    for (const SensorInfo& sensor : signals.Sensors()) {
        sensors.push_back({{"id", sensor.id},
                           {"name", sensor.name},
                           {"coolAt", sensor.coolAt},
                           {"hotAt", sensor.hotAt},
                           {"problem", sensor.problem}});
    }
    return {{"on", status.on},
            {"brightness", status.brightness},
            {"effects", EffectsToJson(scripts)},
            {"effectsFolder", scripts.Folder()},
            {"sensors", std::move(sensors)},
            {"devices", std::move(devices)},
            {"others", std::move(others)},
            {"rivals", directory.Rivals()}};
}

// {"usb-0b05-1b30": ["FF0000FF0000..."]}: one text per zone, 6 characters per LED.
json ColorsToJson(const std::vector<DeviceColors>& colors)
{
    json devices = json::object();
    for (const DeviceColors& device : colors) {
        json zones = json::array();
        for (const std::vector<Rgb>& zone : device.colors) zones.push_back(ColorsToText(zone));
        devices[device.id] = std::move(zones);
    }
    return devices;
}

// The live colors, and what was measured for the lights that follow something.
std::string FrameToText(const std::vector<DeviceColors>& colors, const SignalReadings& readings)
{
    json frame{{"event", "frame"}, {"devices", ColorsToJson(colors)}, {"temperatures", readings.temperatures}};
    if (readings.loudness) frame["loudness"] = *readings.loudness;
    if (readings.screen) frame["screen"] = *readings.screen;
    return DumpJson(frame);
}

} // namespace

Api::Api(LightingEngine& engine, DeviceDirectory& devices, Signals& signals, ScriptEffects& scripts,
         std::function<void()> requestStop)
    : engine_(engine),
      devices_(devices),
      signals_(signals),
      scripts_(scripts),
      requestStop_(std::move(requestStop)),
      framePump_([this](std::stop_token stop) { PumpFrames(stop); })
{
}

Api::~Api() = default;

void Api::Attach(PipeServer* server)
{
    const std::scoped_lock lock(mutex_);
    server_ = server;
}

void Api::NotifyChanged(uint32_t except)
{
    const std::scoped_lock lock(mutex_);
    if (server_ != nullptr) server_->Broadcast(DumpJson({{"event", "changed"}}), except);
}

void Api::OnDisconnect(uint32_t client)
{
    const std::scoped_lock lock(mutex_);
    frameWatchers_.erase(client);
}

std::string Api::OnMessage(uint32_t client, std::string_view message)
{
    json reply{{"id", nullptr}};
    try {
        const json request = ParseJson(message);
        if (!request.is_object()) throw RequestError{"Not a JSON object"};
        if (const auto id = request.find("id"); id != request.end() && id->is_number_integer()) reply["id"] = *id;

        const std::string& method = TextParameter(request, "method");
        const auto given = request.find("params");
        const json params = given != request.end() && given->is_object() ? *given : json::object();

        json result = json::object();
        bool changed = false;

        if (method == "hello") {
            result = {{"version", kAppVersion}, {"protocol", kProtocolVersion}, {"service", !requestStop_}};
        } else if (method == "getState") {
            result = StateToJson(engine_, devices_, signals_, scripts_);
        } else if (method == "setZone") {
            const json& light = Parameter(params, "light");
            Require(engine_.EditZones(TextParameter(params, "device"), TextParameter(params, "zone"),
                                      [&](ZoneSettings& zone) { zone = ZoneSettingsFromJson(light, zone); }));
            changed = true;
        } else if (method == "setLedCount") {
            Require(engine_.SetLedCount(TextParameter(params, "device"), TextParameter(params, "zone"),
                                        IntParameter(params, "count")));
            changed = true;
        } else if (method == "setDeviceEnabled") {
            const std::string& device = TextParameter(params, "device");
            const bool enabled = BoolParameter(params, "enabled");
            if (engine_.SetDeviceEnabled(device, enabled)) {
                devices_.RequestScan(); // Closes an experimental device that was turned off.
            } else {
                Require(enabled && devices_.TurnOn(device));
            }
            changed = true;
        } else if (method == "setMaster") {
            engine_.SetMaster(BoolParameter(params, "on"), IntParameter(params, "brightness"));
            changed = true;
        } else if (method == "setMemoryEnabled") {
            engine_.SetMemoryEnabled(BoolParameter(params, "enabled"));
            devices_.RequestScan();
            changed = true;
        } else if (method == "identify") {
            Require(engine_.ShowTest(TextParameter(params, "device"),
                                     {.kind = TestPattern::Kind::Blink, .zone = TextParameter(params, "zone")},
                                     kIdentifyTime));
        } else if (method == "testLight") {
            Require(engine_.ShowTest(TextParameter(params, "device"), TestParameter(params), kTestTime));
        } else if (method == "endTest") {
            Require(engine_.EndTest(TextParameter(params, "device")));
        } else if (method == "screen") { // From TidalPCARGB.Screen.exe
            result["wanted"] = signals_.ReceiveScreen(ScreenParameter(params));
        } else if (method == "rescan") {
            devices_.RequestScan();
        } else if (method == "stop") {
            if (!requestStop_) throw RequestError{"A Windows service is stopped in the Services app"};
            LogInfo("A client asked to stop");
            requestStop_();
        } else if (method == "watchFrames") {
            const bool on = BoolParameter(params, "on");
            {
                const std::scoped_lock lock(mutex_);
                if (on) {
                    frameWatchers_.insert(client);
                } else {
                    frameWatchers_.erase(client);
                }
            }
            watchersChanged_.notify_all();
        } else {
            throw RequestError{"Unknown method: " + method};
        }

        if (changed) NotifyChanged(client);
        reply["result"] = std::move(result);
    } catch (const RequestError& error) {
        reply["error"] = error.message;
    } catch (const std::exception& error) {
        LogError("A client request failed: {}", error.what());
        reply["error"] = "Internal error";
    }
    return DumpJson(reply);
}

void Api::PumpFrames(std::stop_token stop)
{
    while (!stop.stop_requested()) {
        {
            std::unique_lock lock(mutex_);
            if (!watchersChanged_.wait(lock, stop, [this] { return !frameWatchers_.empty(); })) return;
        }
        const std::string message = FrameToText(engine_.Colors(), signals_.Readings());

        std::unique_lock lock(mutex_);
        if (server_ != nullptr) {
            for (const uint32_t client : frameWatchers_) server_->Send(client, message, /*droppable*/ true);
        }
        watchersChanged_.wait_for(lock, stop, kPreviewFrameTime, [] { return false; });
    }
}

} // namespace tidal
