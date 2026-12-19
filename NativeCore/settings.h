#pragma once
#include <windows.h>
#include <shlobj.h>
#include <string>
#include <stdexcept>
namespace atrium {
// Temporary native development data directory, deliberately isolated from the legacy app.
inline std::wstring DataDirectory() {
    PWSTR path = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path))) throw std::runtime_error("LocalAppData unavailable");
    std::wstring dir(path); CoTaskMemFree(path); dir += L"\\TouchToysNativeDev";
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) throw std::runtime_error("Cannot create native data directory");
    return dir;
}
}
