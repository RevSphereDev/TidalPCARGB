#pragma once
#include <windows.h>

namespace tidal {

// Takes away all special rights of a program for good, except the harmless one that every program has. Meant for a
// program that has not started to run yet. When it returns false, GetLastError tells why.
bool RemovePrivileges(HANDLE process);

} // namespace tidal
