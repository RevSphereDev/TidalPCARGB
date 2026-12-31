#pragma once
#include <filesystem>
#include <string>

namespace tidal {

// C:\ProgramData\TidalPCARGB
std::filesystem::path ServiceDataFolder();

// C:\Users\<name>\AppData\Local\TidalPCARGB
std::filesystem::path UserDataFolder();

// Creates a folder that only the system and administrators can write to, or checks an existing one.
//
// Everyone may create folders in ProgramData. A folder that a normal user made there could contain
// links that make our SYSTEM service overwrite any file, so such a folder is refused.
bool PrepareProtectedFolder(const std::filesystem::path& folder, std::string& error);

// Creates a folder where normal users can put files, for example in a protected folder. What is in it must not be
// trusted: it can be a link to anywhere.
bool PrepareSharedFolder(const std::filesystem::path& folder, std::string& error);

// True when normal users cannot change what is in this folder.
bool IsProtected(const std::filesystem::path& folder);

} // namespace tidal
