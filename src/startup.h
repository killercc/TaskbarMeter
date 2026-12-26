#pragma once
#include <windows.h>

namespace meter {
// All operations are scoped to the current user. Tests substitute a volatile key.
struct StartupEntry {
    const wchar_t* key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    LSTATUS read(bool& enabled) const;
    LSTATUS set(bool enabled) const;
};
} // namespace meter
