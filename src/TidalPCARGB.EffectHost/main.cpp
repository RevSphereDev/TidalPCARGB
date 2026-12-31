// Runs the scripts of light effects. The service starts it in a sandbox, see ScriptHost.h.
#include "scripts/ScriptHost.h"

#include <cstdio>
#include <cstdlib>

int wmain(int argc, wchar_t** argv)
{
    if (argc != 4) {
        std::puts("The lighting service of TidalPCARGB starts this program itself.");
        return 2;
    }
    const auto handle = [&](int i) { return reinterpret_cast<HANDLE>(std::wcstoull(argv[i], nullptr, 10)); };
    tidal::ServeScripts(handle(1), handle(2), handle(3));
    return 1;
}
