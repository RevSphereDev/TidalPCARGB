#pragma once
#include "engine/DeviceManager.h"
#include "engine/LightingEngine.h"
#include "engine/ScriptEffects.h"
#include "engine/Signals.h"
#include "ipc/PipeServer.h"

#include <condition_variable>
#include <functional>
#include <mutex>
#include <set>
#include <stop_token>
#include <string>
#include <thread>

namespace tidal {

inline constexpr const wchar_t* kPipeName = L"\\\\.\\pipe\\TidalPCARGB";
inline constexpr const char* kAppVersion = "0.4.0";
inline constexpr int kProtocolVersion = 3;

// What clients can ask for, as JSON.
//
// Request:  {"id": 1, "method": "setZone", "params": {...}}
// Reply:    {"id": 1, "result": {...}} or {"id": 1, "error": "What went wrong"}
// Event:    {"event": "changed"} or {"event": "frame", "devices": {...}, "temperatures": {...}, "loudness": 0.5}
class Api final : public PipeHandler {
public:
    // `requestStop` lets clients stop the program. Leave it empty for a Windows service, which is
    // stopped through Windows instead.
    Api(LightingEngine& engine, DeviceDirectory& devices, Signals& signals, ScriptEffects& scripts,
        std::function<void()> requestStop);
    ~Api() override;

    // Must be called before the server starts, and with null before the server goes away.
    void Attach(PipeServer* server);

    std::string OnMessage(uint32_t client, std::string_view message) override;
    void OnDisconnect(uint32_t client) override;

    // Tells clients to call getState again. The one that made the change knows already.
    void NotifyChanged(uint32_t except = 0);

private:
    void PumpFrames(std::stop_token stop);

    LightingEngine& engine_;
    DeviceDirectory& devices_;
    Signals& signals_;
    ScriptEffects& scripts_;
    const std::function<void()> requestStop_;

    std::mutex mutex_;
    PipeServer* server_ = nullptr;     // Guarded by mutex_
    std::set<uint32_t> frameWatchers_; // Guarded by mutex_
    std::condition_variable_any watchersChanged_;
    std::jthread framePump_; // Last, so that it stops before the rest goes away.
};

} // namespace tidal
