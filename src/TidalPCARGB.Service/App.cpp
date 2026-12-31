#include "App.h"

#include "ProtectedFolder.h"
#include "common/Log.h"
#include "hal/ScreenHelper.h"

namespace tidal {

namespace {

constexpr std::chrono::seconds kSaveDelay{1}; // Moving a slider causes many changes. Save them once.

} // namespace

std::filesystem::path ProgramFolder()
{
    std::wstring path(32768, L'\0');
    path.resize(::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return std::filesystem::path(path).parent_path();
}

App::App(std::filesystem::path dataFolder, std::function<void()> requestStop)
    : settingsFile_(dataFolder / L"settings.json"),
      effectsFolder_(dataFolder / L"Effects"),
      requestStop_(std::move(requestStop))
{
}

App::~App()
{
    Stop();
}

bool App::Start(std::string& error)
{
    LogInfo("TidalPCARGB {} starts {}", kAppVersion, requestStop_ ? "as a normal program" : "as a Windows service");

    LightingEngine::Events events;
    events.settingsChanged = [this] {
        {
            const std::scoped_lock lock(mutex_);
            unsaved_ = true;
        }
        changed_.notify_all();
    };
    events.devicesChanged = [this] { api_->NotifyChanged(); };

    signals_ = std::make_unique<SystemSignals>([this] { api_->NotifyChanged(); }, [](std::string& problem) {
        return StartScreenHelper(ProgramFolder() / L"TidalPCARGB.Screen.exe", kPipeName, problem);
    });
    if (std::string problem; !PrepareSharedFolder(effectsFolder_, problem)) LogWarning("{}", problem);
    // A service and a normal program can start at the same time, so they do not use the same sandbox.
    scripts_ = std::make_unique<ScriptLibrary>(ProgramFolder() / L"effects", effectsFolder_,
                                               ProgramFolder() / L"TidalPCARGB.EffectHost.exe",
                                               requestStop_ ? L"TidalPCARGB.Effects.User" : L"TidalPCARGB.Effects");
    engine_ = std::make_unique<LightingEngine>(LoadSettings(settingsFile_), std::move(events), signals_.get(), scripts_.get());
    devices_ = std::make_unique<DeviceManager>(
        *engine_, DeviceCatalog(DeviceModels::Load(ProgramFolder() / L"devices")), [this] { api_->NotifyChanged(); });
    api_ = std::make_unique<Api>(*engine_, *devices_, *signals_, *scripts_, requestStop_);
    server_ = std::make_unique<PipeServer>(*api_);

    // The pipe comes first: it also tells us whether another instance is running already.
    api_->Attach(server_.get());
    if (!server_->Start(kPipeName, error)) {
        LogError("{}", error);
        Stop();
        return false;
    }
    saver_ = std::jthread([this](std::stop_token stop) { SaveChanges(stop); });
    devices_->Start();
    scripts_->Watch([this] {
        engine_->ScriptsChanged();
        api_->NotifyChanged();
    });
    return true;
}

void App::Stop()
{
    if (!engine_) return;

    // From the outside to the inside: clients, new devices, then the lights. The API stays until
    // the last device is closed and nothing is measured any more, because both report to it.
    api_->Attach(nullptr);
    server_.reset();
    devices_.reset();
    scripts_->Stop();
    for (const std::string& id : engine_->DeviceIds()) engine_->RemoveDevice(id);
    signals_->Stop();

    saver_ = {}; // Saves what is still unsaved.
    api_.reset();
    engine_.reset();
    scripts_.reset();
    signals_.reset();
    LogInfo("TidalPCARGB stopped");
}

void App::SaveChanges(std::stop_token stop)
{
    std::unique_lock lock(mutex_);
    while (changed_.wait(lock, stop, [this] { return unsaved_; })) {
        changed_.wait_for(lock, stop, kSaveDelay, [] { return false; });
        unsaved_ = false;
        lock.unlock();
        SaveSettings(settingsFile_, engine_->CurrentSettings());
        lock.lock();
    }
}

} // namespace tidal
