#pragma once
#include <filesystem>
#include <string>

namespace tidal {

// Starts TidalPCARGB.Screen.exe, which reads the screen and connects to `pipe`. A service starts it for the person
// who is signed in at the PC, with their normal rights. Fails while nobody is signed in.
bool StartScreenHelper(const std::filesystem::path& program, const std::wstring& pipe, std::string& error);

} // namespace tidal
