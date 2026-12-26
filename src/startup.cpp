#include "startup.h"
#include <cwchar>

namespace meter {
namespace {
constexpr wchar_t valueName[] = L"TaskbarMeter";
constexpr wchar_t suffix[] = L"\" /show";

// The Run key accepts a command line of at most 260 characters. /show
// preserves any already-running instance instead of toggling it off.
LSTATUS commandLine(wchar_t (&command)[MAX_PATH + 1]) {
    wchar_t exe[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr,exe,ARRAYSIZE(exe));
    if (!length) return GetLastError();
    if (length + 1 + (ARRAYSIZE(suffix) - 1) > MAX_PATH)
        return ERROR_FILENAME_EXCED_RANGE;
    swprintf_s(command,L"\"%ls%ls",exe,suffix);
    return ERROR_SUCCESS;
}

bool missing(LSTATUS result) {
    return result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND;
}
} // namespace

LSTATUS StartupEntry::read(bool& enabled) const {
    enabled = false;
    wchar_t current[MAX_PATH + 1]{};
    DWORD bytes = sizeof(current);
    const LSTATUS result = RegGetValueW(HKEY_CURRENT_USER,key,valueName,
        RRF_RT_REG_SZ | RRF_NOEXPAND,nullptr,current,&bytes);
    if (missing(result)) return ERROR_SUCCESS;
    if (result == ERROR_MORE_DATA || result == ERROR_UNSUPPORTED_TYPE)
        return ERROR_ALREADY_EXISTS;
    if (result != ERROR_SUCCESS) return result;
    wchar_t expected[MAX_PATH + 1]{};
    const LSTATUS status = commandLine(expected);
    if (status != ERROR_SUCCESS) return status;
    // Never replace or delete another copy's registration without consent.
    if (_wcsicmp(current,expected) != 0) return ERROR_ALREADY_EXISTS;
    enabled = true;
    return ERROR_SUCCESS;
}

LSTATUS StartupEntry::set(bool enabled) const {
    // Re-read when the user clicks, since the menu may have been open a while.
    bool active = false;
    LSTATUS result = read(active);
    if (result != ERROR_SUCCESS || active == enabled) return result;
    if (!enabled) {
        result = RegDeleteKeyValueW(HKEY_CURRENT_USER,key,valueName);
        return missing(result) ? ERROR_SUCCESS : result;
    }
    wchar_t command[MAX_PATH + 1]{};
    result = commandLine(command);
    if (result != ERROR_SUCCESS) return result;
    const auto bytes = static_cast<DWORD>((wcslen(command) + 1) * sizeof(wchar_t));
    return RegSetKeyValueW(HKEY_CURRENT_USER,key,valueName,REG_SZ,command,bytes);
}
} // namespace meter
