#include "scripts/ScriptHost.h"

#include "common/Log.h"
#include "hal/Privileges.h"

#include <userenv.h>

#include <array>
#include <cstring>
#include <format>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "userenv.lib")

namespace tidal {

namespace {

constexpr std::chrono::seconds kPauseAfterFailure{30};
constexpr size_t kMaxProcessMemory = 512 * 1024 * 1024; // Many zones can have a copy of a script.

struct SidFreer {
    void operator()(void* sid) const noexcept { ::FreeSid(sid); }
};
using UniqueSid = std::unique_ptr<void, SidFreer>;

// The settings for a new process, as Windows wants them. What is added must stay alive until the process exists.
class StartAttributes {
public:
    explicit StartAttributes(DWORD count)
    {
        SIZE_T size = 0;
        ::InitializeProcThreadAttributeList(nullptr, count, 0, &size);
        memory_.resize(size);
        good_ = ::InitializeProcThreadAttributeList(Get(), count, 0, &size) != FALSE;
        initialized_ = good_;
    }
    ~StartAttributes()
    {
        if (initialized_) ::DeleteProcThreadAttributeList(Get());
    }
    StartAttributes(const StartAttributes&) = delete;
    StartAttributes& operator=(const StartAttributes&) = delete;

    template <class T>
    void Add(DWORD_PTR attribute, T& value)
    {
        good_ = good_ && ::UpdateProcThreadAttribute(Get(), 0, attribute, &value, sizeof(T), nullptr, nullptr);
    }
    bool Good() const { return good_; }
    LPPROC_THREAD_ATTRIBUTE_LIST Get() { return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory_.data()); }

private:
    std::vector<std::byte> memory_;
    bool initialized_ = false;
    bool good_ = false;
};

UniqueHandle MakeJob()
{
    UniqueHandle job(::CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS |
                                              JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;
    limits.ProcessMemoryLimit = kMaxProcessMemory;
    if (!job || !::SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return {};
    return job;
}

} // namespace

ScriptHost::ScriptHost(std::filesystem::path program, std::wstring sandboxName)
    : program_(std::move(program)), sandboxName_(std::move(sandboxName))
{
}

ScriptHost::~ScriptHost()
{
    End();
    if (hasSandbox_) ::DeleteAppContainerProfile(sandboxName_.c_str());
}

DWORD ScriptHost::ProcessId() const
{
    const std::scoped_lock lock(mutex_);
    return process_ ? ::GetProcessId(process_.get()) : 0;
}

bool ScriptHost::Start(std::string& error)
{
    const auto failed = [&](const char* what, DWORD code) {
        error = std::format("Effects from scripts do not work on this PC: {}: {}", what, Win32Message(code));
        End();
        return false;
    };

    PSID rawSid = nullptr;
    HRESULT result = ::CreateAppContainerProfile(sandboxName_.c_str(), L"TidalPCARGB effects",
                                                 L"Runs the light effects of TidalPCARGB", nullptr, 0, &rawSid);
    if (result == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) {
        result = ::DeriveAppContainerSidFromAppContainerName(sandboxName_.c_str(), &rawSid);
    }
    if (FAILED(result)) return failed("no sandbox", static_cast<DWORD>(result));
    const UniqueSid sid(rawSid);
    hasSandbox_ = true;

    SECURITY_ATTRIBUTES inherited{.nLength = sizeof(inherited), .bInheritHandle = TRUE};
    const UniqueHandle section(::CreateFileMappingW(INVALID_HANDLE_VALUE, &inherited, PAGE_READWRITE, 0, kSharedSize, nullptr));
    asked_.reset(::CreateEventW(&inherited, FALSE, FALSE, nullptr));
    answered_.reset(::CreateEventW(&inherited, FALSE, FALSE, nullptr));
    if (section) shared_.reset(::MapViewOfFile(section.get(), FILE_MAP_ALL_ACCESS, 0, 0, kSharedSize));
    job_ = MakeJob();
    if (!asked_ || !answered_ || !shared_ || !job_) return failed("no memory", ::GetLastError());

    SECURITY_CAPABILITIES noCapabilities{.AppContainerSid = sid.get()};
    std::array<HANDLE, 3> handles{section.get(), asked_.get(), answered_.get()};
    // Not even what Windows allows for all apps from the Store.
    DWORD packages = PROCESS_CREATION_ALL_APPLICATION_PACKAGES_OPT_OUT;
    DWORD64 mitigations = PROCESS_CREATION_MITIGATION_POLICY_WIN32K_SYSTEM_CALL_DISABLE_ALWAYS_ON |
                          PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_ALWAYS_ON |
                          PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON |
                          PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_REMOTE_ALWAYS_ON |
                          PROCESS_CREATION_MITIGATION_POLICY_STRICT_HANDLE_CHECKS_ALWAYS_ON;
    StartAttributes attributes(4);
    attributes.Add(PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, noCapabilities);
    attributes.Add(PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles);
    attributes.Add(PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY, packages);
    attributes.Add(PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, mitigations);
    if (!attributes.Good()) return failed("no sandbox", ::GetLastError());

    STARTUPINFOEXW startup{.StartupInfo = {.cb = sizeof(startup)}, .lpAttributeList = attributes.Get()};
    std::wstring command = std::format(L"\"{}\" {} {} {}", program_.native(), reinterpret_cast<uintptr_t>(section.get()),
                                       reinterpret_cast<uintptr_t>(asked_.get()), reinterpret_cast<uintptr_t>(answered_.get()));
    std::array<wchar_t, MAX_PATH> system{};
    ::GetSystemDirectoryW(system.data(), static_cast<UINT>(system.size()));
    PROCESS_INFORMATION process{};
    if (!::CreateProcessW(program_.c_str(), command.data(), nullptr, nullptr, TRUE,
                          EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | DETACHED_PROCESS, nullptr, system.data(),
                          &startup.StartupInfo, &process)) {
        return failed("the program did not start", ::GetLastError());
    }
    process_.reset(process.hProcess);
    const UniqueHandle thread(process.hThread);
    // The service has rights that a script must never get.
    if (!RemovePrivileges(process_.get()) || !::AssignProcessToJobObject(job_.get(), process_.get()) || ::ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
        const DWORD code = ::GetLastError();
        ::TerminateProcess(process_.get(), 1);
        return failed("no limits", code);
    }
    return true;
}

void ScriptHost::End()
{
    job_.reset(); // Ends the process.
    if (process_) ::WaitForSingleObject(process_.get(), 2000);
    process_.reset();
    asked_.reset();
    answered_.reset();
    shared_.reset();
    loaded_.clear();
}

std::optional<ScriptAnswer> ScriptHost::Ask(const ScriptRequest& request, size_t leds, std::string& error)
{
    const std::vector<std::byte> message = ToBytes(request);
    if (message.size() > kMaxMessage) {
        error = "It is too large.";
        return std::nullopt;
    }
    auto* const shared = static_cast<std::byte*>(shared_.get());
    auto size = static_cast<uint32_t>(message.size());
    std::memcpy(shared, &size, sizeof(size));
    std::memcpy(shared + sizeof(size), message.data(), message.size());
    ::SetEvent(asked_.get());

    const HANDLE handles[]{answered_.get(), process_.get()};
    const DWORD result = ::WaitForMultipleObjects(2, handles, FALSE, static_cast<DWORD>(kPatience.count()));
    if (result == WAIT_OBJECT_0) {
        // The other side can still write here, so everything is copied once and checked afterwards.
        std::memcpy(&size, shared, sizeof(size));
        if (size <= kMaxMessage) {
            const std::vector<std::byte> bytes(shared + sizeof(size), shared + sizeof(size) + size);
            if (auto answer = ParseAnswer(bytes, leds)) return answer;
        }
    }
    error = result == WAIT_OBJECT_0 ? "It broke the program that runs it."
            : result == WAIT_OBJECT_0 + 1 ? "The program that runs it stopped."
                                          : "It is too slow.";
    End();
    return std::nullopt;
}

ScriptAnswer ScriptHost::Draw(uint32_t script, const std::string& text, const std::string& zone, ScriptPicture picture)
{
    const std::scoped_lock lock(mutex_);
    if (!process_) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= nextStart_) {
            startError_.clear();
            if (!Start(startError_)) {
                nextStart_ = now + kPauseAfterFailure;
                LogError("{}", startError_);
            }
        }
        if (!process_) return {.result = ScriptAnswer::Result::NoSandbox, .error = startError_};
    }

    // A script that ends the process gets the same answer as one that is slow: it may try again a few times.
    ScriptAnswer broken{.result = ScriptAnswer::Result::TooSlow};
    if (!loaded_.contains(script)) {
        if (!Ask(LoadScript{.script = script, .text = text}, 0, broken.error)) return broken;
        loaded_.insert(script);
    }
    const size_t leds = picture.leds.size();
    auto answer = Ask(DrawScript{.script = script, .zone = zone, .picture = std::move(picture)}, leds, broken.error);
    return answer ? std::move(*answer) : broken;
}

void ScriptHost::Forget(uint32_t script)
{
    const std::scoped_lock lock(mutex_);
    std::string ignored;
    if (loaded_.erase(script) > 0) Ask(ForgetScript{.script = script}, 0, ignored);
}

} // namespace tidal
