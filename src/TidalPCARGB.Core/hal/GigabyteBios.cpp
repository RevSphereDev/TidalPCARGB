#include "hal/GigabyteBios.h"

#include <evntrace.h>
#include <sddl.h>
#include <wmistr.h>

#include <algorithm>
#include <cstring>
#include <vector>

#pragma comment(lib, "advapi32.lib")

namespace tidal {

namespace {

constexpr DWORD kLockTimeoutMs = 500;

constexpr std::array kBoards{
    GigabyteBoard{.name = "X570 AORUS PRO WIFI",
                  .memorySlots = {0, 2, 1, 3},
                  .sensors = {.selectPort = 0xA45, .cpu = 0x2B, .chipset = 0x2E, .board = 0x29}},
};

// The WMI class GSA1_ACPIMethod in root\WMI.
constexpr GUID kFunctionsGuid{0xDEADBEEF, 0x2001, 0x0000, {0x00, 0xA0, 0xC9, 0x06, 0x29, 0x10, 0x00, 0x00}};
constexpr const wchar_t* kFunctionsInstance = L"ACPI\\PNP0C14\\GSADEV0_0";

// Windows has had these functions since Windows 2000, but its SDK does not declare them. They do the same as
// calling the WMI class, without a detour through two other processes for each of the many small transfers.
class WindowsBiosFunctions final : public BiosFunctions {
public:
    ~WindowsBiosFunctions() override
    {
        if (block_ != nullptr) close_(block_);
    }

    DWORD Open()
    {
        const HMODULE library = ::GetModuleHandleW(L"advapi32.dll");
        if (library == nullptr) return ::GetLastError();
        const auto open = reinterpret_cast<ULONG(WINAPI*)(const GUID*, ULONG, HANDLE*)>(::GetProcAddress(library, "WmiOpenBlock"));
        execute_ = reinterpret_cast<decltype(execute_)>(::GetProcAddress(library, "WmiExecuteMethodW"));
        close_ = reinterpret_cast<decltype(close_)>(::GetProcAddress(library, "WmiCloseBlock"));
        if (open == nullptr || execute_ == nullptr || close_ == nullptr) return ERROR_PROC_NOT_FOUND;
        return open(&kFunctionsGuid, WMIGUID_EXECUTE, &block_);
    }

    std::optional<uint32_t> Call(uint32_t function, std::span<const uint8_t> input) override
    {
        std::vector<uint8_t> bytes(input.begin(), input.end());
        std::array<uint8_t, 64> output{};
        ULONG size = static_cast<ULONG>(output.size());
        const ULONG result = execute_(block_, kFunctionsInstance, function, static_cast<ULONG>(bytes.size()),
                                      bytes.data(), &size, output.data());
        uint32_t answer = 0;
        if (result != ERROR_SUCCESS || size < sizeof(answer)) return std::nullopt;
        std::memcpy(&answer, output.data(), sizeof(answer));
        return answer;
    }

private:
    HANDLE block_ = nullptr;
    ULONG(WINAPI* execute_)(HANDLE, const wchar_t*, ULONG, ULONG, void*, ULONG*, void*) = nullptr;
    ULONG(WINAPI* close_)(HANDLE) = nullptr;
};

} // namespace

std::unique_ptr<BiosFunctions> BiosFunctions::Open(std::string& error)
{
    auto bios = std::make_unique<WindowsBiosFunctions>();
    if (const DWORD result = bios->Open(); result != ERROR_SUCCESS) {
        error = result == ERROR_ACCESS_DENIED ? std::string("Administrator rights are needed to use the functions of the BIOS")
                                              : "Cannot open the functions of the BIOS: " + Win32Message(result);
        return nullptr;
    }
    return bios;
}

const GigabyteBoard* FindGigabyteBoard(std::string_view name)
{
    const auto found = std::ranges::find(kBoards, name, &GigabyteBoard::name);
    return found == kBoards.end() ? nullptr : &*found;
}

UniqueHandle OpenSharedLock(const wchar_t* name, std::string& error)
{
    // If we are the first, programs without administrator rights must still be able to wait on it.
    SECURITY_ATTRIBUTES attributes{.nLength = sizeof(SECURITY_ATTRIBUTES)};
    ::ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x00100001;;;WD)",
                                                           SDDL_REVISION_1, &attributes.lpSecurityDescriptor, nullptr);
    UniqueHandle lock(::CreateMutexW(attributes.lpSecurityDescriptor ? &attributes : nullptr, FALSE, name));
    if (!lock) lock.reset(::OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, name));
    if (!lock) error = "Cannot open the lock " + Narrow(name) + ": " + Win32Message(::GetLastError());
    ::LocalFree(attributes.lpSecurityDescriptor);
    return lock;
}

bool TakeSharedLock(HANDLE lock)
{
    const DWORD wait = ::WaitForSingleObject(lock, kLockTimeoutMs);
    // "Abandoned" means another program died while holding it. We own it now all the same.
    return wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
}

} // namespace tidal
