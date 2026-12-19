#pragma once
#include <windows.h>
#include <array>
#include <span>
#include <filesystem>
namespace touchtoys::app {
// Cooperating legacy and Core launchers must not overlap a manual native test.
// This is not a security boundary against arbitrary same-user processes.
inline constexpr const wchar_t* ManualConflicts[]{
    L"Local\\TouchAssistant.3B00E537",L"Local\\TouchAssistant.Manual",
    L"Local\\TouchAssistant.SmokeTest",L"Local\\TouchAssistant.ResourceBaseline",
    L"Local\\TouchToys.Core.Supervisor.v1"
};
class ManualTestGuard{
    std::array<HANDLE,5> held_{};
public:
    ManualTestGuard()=default;
    ManualTestGuard(const ManualTestGuard&)=delete;
    ManualTestGuard& operator=(const ManualTestGuard&)=delete;
    ~ManualTestGuard(){for(auto h:held_)if(h){ReleaseMutex(h);CloseHandle(h);}}
    // The supervisor retains its separate reservation and other conflicts.
    // Only the ordinary instance slot is handed back for its trusted child.
    bool ReleaseSlot(size_t slot)noexcept{
        if(slot>=held_.size()||!held_[slot])return false;
        if(!ReleaseMutex(held_[slot]))return false;
        if(!CloseHandle(held_[slot]))return false;
        held_[slot]=nullptr;return true;
    }
    bool Acquire(std::span<const wchar_t* const> names=ManualConflicts)noexcept{
        if(names.empty()||names.size()>held_.size())return false;
        for(auto h:held_)if(h)return false;
        for(size_t i=0;i<names.size();++i){
            auto h=CreateMutexW(nullptr,TRUE,names[i]);
            const auto error=GetLastError();
            if(!h)return false;
            if(error==ERROR_ALREADY_EXISTS){CloseHandle(h);return false;}
            held_[i]=h;
        }
        return true;
    }
};
inline std::filesystem::path ManualTestSettingsPath(const std::filesystem::path& local){
    return local/L"TouchToysNativeDev"/L"ManualTest"/L"settings.json";
}
// No redirect through existing junctions/symlinks in the test-owned path.
// This is a preflight against accidental redirection, not a hostile-user race guarantee.
inline bool ManualPlainPath(const std::filesystem::path& p,bool directory)noexcept{
    const auto attrs=GetFileAttributesW(p.c_str());
    if(attrs==INVALID_FILE_ATTRIBUTES){
        const auto error=GetLastError();return error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND;
    }
    return !(attrs&FILE_ATTRIBUTE_REPARSE_POINT)&&bool(attrs&FILE_ATTRIBUTE_DIRECTORY)==directory;
}
inline bool ManualSettingsPreflight(const std::filesystem::path& local){
    auto path=ManualTestSettingsPath(local);auto lock=path;lock+=L".writer.lock";
    return ManualPlainPath(path.parent_path().parent_path(),true)&&ManualPlainPath(path.parent_path(),true)&&
        ManualPlainPath(path,false)&&ManualPlainPath(lock,false);
}
}
