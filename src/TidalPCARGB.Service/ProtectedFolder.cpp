#include "ProtectedFolder.h"

#include "common/Win32.h"

#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>

#include <format>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

namespace tidal {

namespace {

constexpr const wchar_t* kFolderName = L"TidalPCARGB";

// Owner: administrators. System and administrators: full access. Users: read. Nothing inherited.
constexpr const wchar_t* kAccess = L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200A9;;;BU)";

// Users: add files and folders here, but not delete this folder. Read, change and delete what is in it.
constexpr const wchar_t* kSharedAccess =
    L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;;0x1201BF;;;BU)(A;OICIIO;0x1301BF;;;BU)";

constexpr ACCESS_MASK kChangeRights = FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_DELETE_CHILD | DELETE | WRITE_DAC |
                                      WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL;

struct LocalFreer {
    void operator()(void* memory) const noexcept { ::LocalFree(memory); }
};
using UniqueDescriptor = std::unique_ptr<void, LocalFreer>;

std::filesystem::path KnownFolder(const GUID& id)
{
    PWSTR path = nullptr;
    std::filesystem::path result;
    if (SUCCEEDED(::SHGetKnownFolderPath(id, 0, nullptr, &path))) result = path;
    ::CoTaskMemFree(path);
    return result;
}

bool IsTrusted(PSID sid)
{
    if (::IsWellKnownSid(sid, WinLocalSystemSid) || ::IsWellKnownSid(sid, WinBuiltinAdministratorsSid) ||
        ::IsWellKnownSid(sid, WinCreatorOwnerSid)) {
        return true;
    }
    // Windows' own installer, which owns everything in Program Files.
    PSID installer = nullptr;
    if (!::ConvertStringSidToSidW(L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464", &installer)) {
        return false;
    }
    const bool same = ::EqualSid(sid, installer) != FALSE;
    ::LocalFree(installer);
    return same;
}

// Also succeeds when it is already there.
bool CreateFolder(const std::filesystem::path& folder, const wchar_t* access, std::string& error)
{
    SECURITY_ATTRIBUTES attributes{.nLength = sizeof(SECURITY_ATTRIBUTES)};
    if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(access, SDDL_REVISION_1,
                                                                &attributes.lpSecurityDescriptor, nullptr)) {
        error = std::format("Cannot prepare {}: {}", Narrow(folder.wstring()), Win32Message(::GetLastError()));
        return false;
    }
    const UniqueDescriptor descriptor(attributes.lpSecurityDescriptor);

    if (!::CreateDirectoryW(folder.c_str(), &attributes) && ::GetLastError() != ERROR_ALREADY_EXISTS) {
        error = std::format("Cannot create {}: {}", Narrow(folder.wstring()), Win32Message(::GetLastError()));
        return false;
    }
    return true;
}

} // namespace

std::filesystem::path ServiceDataFolder()
{
    return KnownFolder(FOLDERID_ProgramData) / kFolderName;
}

std::filesystem::path UserDataFolder()
{
    return KnownFolder(FOLDERID_LocalAppData) / kFolderName;
}

bool IsProtected(const std::filesystem::path& folder)
{
    const DWORD attributes = ::GetFileAttributesW(folder.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        return false;
    }

    PSID owner = nullptr;
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR raw = nullptr;
    if (::GetNamedSecurityInfoW(folder.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                &owner, nullptr, &acl, nullptr, &raw) != ERROR_SUCCESS) {
        return false;
    }
    const UniqueDescriptor descriptor(raw);
    if (acl == nullptr || !IsTrusted(owner)) return false; // No list at all means that everyone may do everything.

    for (DWORD i = 0; i < acl->AceCount; ++i) {
        void* entry = nullptr;
        if (!::GetAce(acl, i, &entry)) return false;
        const auto* header = static_cast<const ACE_HEADER*>(entry);
        if (header->AceType == ACCESS_DENIED_ACE_TYPE) continue;
        if (header->AceType != ACCESS_ALLOWED_ACE_TYPE) return false; // Something unusual, so do not trust it.
        auto* allowed = static_cast<ACCESS_ALLOWED_ACE*>(entry);
        if ((allowed->Mask & kChangeRights) != 0 && !IsTrusted(&allowed->SidStart)) return false;
    }
    return true;
}

bool PrepareSharedFolder(const std::filesystem::path& folder, std::string& error)
{
    return CreateFolder(folder, kSharedAccess, error);
}

bool PrepareProtectedFolder(const std::filesystem::path& folder, std::string& error)
{
    if (!CreateFolder(folder, kAccess, error)) return false;
    if (!IsProtected(folder)) {
        error = std::format("{} can be changed by normal users, so it is not safe for a service. Delete that folder",
                            Narrow(folder.wstring()));
        return false;
    }
    return true;
}

} // namespace tidal
