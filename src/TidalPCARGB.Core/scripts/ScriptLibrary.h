#pragma once
#include "engine/ScriptEffects.h"
#include "scripts/ScriptHost.h"

#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace tidal {

// Reads effect.json. Returns what is wrong with it, or an empty text.
std::string ParseEffectFile(std::string_view text, ScriptInfo& info);

// All scripts from two folders: those that come with the program, and those of the user. An effect of the user
// replaces one with the same name. Each effect has a folder with effect.json and effect.lua, see effects/README.md.
//
// The user can write to the second folder, but the service has high rights. So links are not followed, and nothing
// from a script ever runs in the service itself.
class ScriptLibrary final : public ScriptEffects {
public:
    // Loads all effects once. The user's folder does not have to exist.
    ScriptLibrary(std::filesystem::path programFolder, std::filesystem::path userFolder, std::filesystem::path hostProgram,
                  std::wstring sandboxName);
    ~ScriptLibrary() override;

    // From now on, changes in the user's folder are noticed. `onChanged` is called from any thread, without a lock,
    // when List() has changed.
    void Watch(std::function<void()> onChanged);
    void Stop();

    std::vector<ScriptInfo> List() const override;
    std::optional<ScriptInfo> Find(std::string_view id) const override;
    std::string Folder() const override;
    std::optional<std::vector<Rgb>> Render(const ZoneSettings& settings, const std::string& zone,
                                           std::span<const LedInfo> leds, double cycles, double seconds,
                                           const SoundLevels& sound, const ScreenColors& screen) override;

    ScriptHost& Host() { return host_; } // For tests

private:
    struct Effect {
        ScriptInfo info; // Its problem is guarded by mutex_. The rest never changes.
        std::string file; // effect.json
        std::string script;
        uint32_t number = 0;
        int strikes = 0;    // Guarded by mutex_, like the rest
        int goodPictures = 0;
        std::map<std::string, std::vector<Rgb>> last; // Per zone, shown when one picture fails
    };
    using Effects = std::map<std::string, std::shared_ptr<Effect>, std::less<>>;

    bool Reload();
    void AddFolder(const std::filesystem::path& folder, const Effects& old, Effects& effects);
    void MakePreview(Effect& effect);
    ScriptAnswer Draw(const Effect& effect, const ZoneSettings& settings, const std::string& zone,
                      std::span<const LedInfo> leds, double cycles, double seconds, const SoundLevels& sound,
                      const ScreenColors& screen);
    void RunWatch(const std::function<void()>& onChanged);

    const std::filesystem::path programFolder_;
    const std::filesystem::path userFolder_;
    ScriptHost host_;
    uint32_t lastNumber_ = 0;

    mutable std::mutex mutex_;
    Effects effects_;                 // Guarded by mutex_
    std::function<void()> onChanged_; // Guarded by mutex_
    UniqueHandle stop_{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::thread watcher_;
};

} // namespace tidal
