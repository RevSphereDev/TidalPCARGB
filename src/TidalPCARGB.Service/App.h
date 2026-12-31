#pragma once
#include "engine/DeviceManager.h"
#include "engine/LightingEngine.h"
#include "engine/SystemSignals.h"
#include "ipc/Api.h"
#include "ipc/PipeServer.h"
#include "scripts/ScriptLibrary.h"

#include <condition_variable>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace tidal {

// Puts all parts together: settings, effects, devices, and the pipe that clients connect to.
class App {
public:
    // Settings and the effects of the user are kept in `dataFolder`. `requestStop` is called when a client wants to end the
    // program; leave it empty when running as a Windows service.
    App(std::filesystem::path dataFolder, std::function<void()> requestStop);
    ~App();

    // Fails, without touching any device, when another instance is running.
    bool Start(std::string& error);

    // Gives the lights back to the hardware and saves the settings.
    void Stop();

private:
    void SaveChanges(std::stop_token stop);

    const std::filesystem::path settingsFile_;
    const std::filesystem::path effectsFolder_;
    const std::function<void()> requestStop_;

    std::unique_ptr<SystemSignals> signals_;
    std::unique_ptr<ScriptLibrary> scripts_;
    std::unique_ptr<LightingEngine> engine_;
    std::unique_ptr<DeviceManager> devices_;
    std::unique_ptr<Api> api_;
    std::unique_ptr<PipeServer> server_;

    std::mutex mutex_;
    bool unsaved_ = false; // Guarded by mutex_
    std::condition_variable_any changed_;
    std::jthread saver_;
};

// The folder that holds this program.
std::filesystem::path ProgramFolder();

} // namespace tidal
