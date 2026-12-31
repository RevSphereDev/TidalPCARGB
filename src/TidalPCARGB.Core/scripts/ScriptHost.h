#pragma once
#include "common/Win32.h"
#include "scripts/ScriptMessages.h"

#include <chrono>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <string>

namespace tidal {

// Runs scripts from strangers in TidalPCARGB.EffectHost.exe, a program of its own in a Windows sandbox (an
// AppContainer without any capability): it cannot read files of the user, use the network, open devices or start
// programs. It only gets a piece of shared memory. When it hangs or crashes, it is ended and started again.
//
// All functions can be called from any thread.
class ScriptHost {
public:
    static constexpr std::chrono::milliseconds kPatience{500}; // Longer than LuaScript::kMaxTime

    // `sandboxName` identifies the sandbox in Windows. Two hosts at the same time need different names.
    ScriptHost(std::filesystem::path program, std::wstring sandboxName);
    ~ScriptHost();
    ScriptHost(const ScriptHost&) = delete;
    ScriptHost& operator=(const ScriptHost&) = delete;

    // `script` is a number that the caller chooses. It always has to stand for the same text.
    ScriptAnswer Draw(uint32_t script, const std::string& text, const std::string& zone, ScriptPicture picture);
    void Forget(uint32_t script);

    // 0 while it does not run. For tests.
    DWORD ProcessId() const;

private:
    struct Unmapper {
        void operator()(void* view) const noexcept { ::UnmapViewOfFile(view); }
    };

    bool Start(std::string& error);
    void End();
    std::optional<ScriptAnswer> Ask(const ScriptRequest& request, size_t leds, std::string& error);

    const std::filesystem::path program_;
    const std::wstring sandboxName_;

    mutable std::mutex mutex_; // Guards everything below
    bool hasSandbox_ = false;
    UniqueHandle process_;
    UniqueHandle job_; // Closing it ends the process, also when the service crashes.
    UniqueHandle asked_;
    UniqueHandle answered_;
    std::unique_ptr<void, Unmapper> shared_;
    std::set<uint32_t> loaded_; // Scripts that the running process knows
    std::string startError_;
    std::chrono::steady_clock::time_point nextStart_{}; // After a failure, it is not tried again all the time.
};

// The other side: answers requests until the process is ended. Runs in the sandbox.
void ServeScripts(HANDLE sharedMemory, HANDLE asked, HANDLE answered);

} // namespace tidal
