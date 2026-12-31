#pragma once
#include <string>

namespace tidal {

// Runs the program as a Windows service. Returns false when Windows did not start it as one.
bool RunAsService();

// Both need administrator rights.
bool InstallService(std::string& error);
bool UninstallService(std::string& error);

} // namespace tidal
