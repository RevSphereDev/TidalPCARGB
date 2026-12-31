#pragma once
#include <windows.h>

#include <memory>
#include <string>
#include <string_view>

namespace tidal {

struct HandleCloser {
    using pointer = HANDLE;
    void operator()(HANDLE handle) const noexcept
    {
        if (handle != nullptr && handle != INVALID_HANDLE_VALUE) ::CloseHandle(handle);
    }
};
using UniqueHandle = std::unique_ptr<HANDLE, HandleCloser>;

// CreateFile reports failure with INVALID_HANDLE_VALUE, most other APIs with null.
inline bool IsValid(const UniqueHandle& handle)
{
    return handle.get() != nullptr && handle.get() != INVALID_HANDLE_VALUE;
}

std::string Narrow(std::wstring_view text);
std::wstring Widen(std::string_view text);

// "Access is denied. (error 5)"
std::string Win32Message(DWORD error);

bool IsElevated();

} // namespace tidal
