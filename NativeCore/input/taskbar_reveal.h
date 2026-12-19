#pragma once
#include <windows.h>
#include <shellapi.h>
#include <filesystem>
#include <charconv>
#include <cstdio>
namespace touchtoys::input {
// The caller must hold the input ownership lease before changing shell state.
// The journal is compatible with the managed resident's recovery format.
inline bool ShouldRestoreTaskbar(UINT previous,UINT current) noexcept {
    return (previous&ABS_AUTOHIDE)!=0 && current==(previous&~ABS_AUTOHIDE);
}
class TaskbarReveal {
    std::filesystem::path journal_;
    static UINT State() noexcept {
        APPBARDATA d{sizeof(d)};
        return static_cast<UINT>(SHAppBarMessage(ABM_GETSTATE,&d));
    }
    static bool Set(UINT state) noexcept {
        APPBARDATA d{sizeof(d)};
        d.hWnd=FindWindowW(L"Shell_TrayWnd",nullptr);
        if(!d.hWnd) return false;
        d.lParam=state;
        SHAppBarMessage(ABM_SETSTATE,&d);
        return State()==state;
    }
    bool Save(UINT state) {
        std::error_code ec;
        std::filesystem::create_directories(journal_.parent_path(),ec);
        if(ec) return false;
        const auto h=CreateFileW(journal_.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE) return false;
        char buffer[16]{};
        const auto length=std::snprintf(buffer,sizeof(buffer),"%u",state);
        DWORD written{};
        const bool ok=length>0 && WriteFile(h,buffer,DWORD(length),&written,nullptr) &&
            written==DWORD(length) && FlushFileBuffers(h);
        CloseHandle(h);
        if(!ok) DeleteFileW(journal_.c_str());
        return ok;
    }
public:
    explicit TaskbarReveal(std::filesystem::path journal):journal_(std::move(journal)) {}
    const std::filesystem::path& Journal() const noexcept {return journal_;}
    // Read-only; never acquire ownership, restore, or delete a journal here.
    static bool JournalAbsent(const std::filesystem::path& path)noexcept{
        if(path.empty())return false;
        if(GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES)return false;
        const auto error=GetLastError();
        return error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND;
    }
    // Never override a different current shell state. Retain the journal if
    // Explorer is unavailable or restoration fails, so the next run can retry.
    bool Restore() {
        const auto h=CreateFileW(journal_.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE) return GetLastError()==ERROR_FILE_NOT_FOUND || GetLastError()==ERROR_PATH_NOT_FOUND;
        char buffer[32]{};
        DWORD count{};
        const bool read=ReadFile(h,buffer,sizeof(buffer)-1,&count,nullptr)!=FALSE;
        CloseHandle(h);
        UINT previous{};
        const auto parse=std::from_chars(buffer,buffer+count,previous);
        if(!read || parse.ec!=std::errc{} || parse.ptr!=buffer+count || !(previous&ABS_AUTOHIDE)) return false;
        if(!FindWindowW(L"Shell_TrayWnd",nullptr)) return false;
        if(ShouldRestoreTaskbar(previous,State()) && !Set(previous)) return false;
        return DeleteFileW(journal_.c_str())!=FALSE;
    }
    bool Reveal() {
        const auto hwnd=FindWindowW(L"Shell_TrayWnd",nullptr);
        if(!hwnd) return false;
        const UINT state=State();
        if(state&ABS_AUTOHIDE) {
            if(!Save(state)) return false;
            if(!Set(state&~ABS_AUTOHIDE)) { Restore(); return false; }
        }
        ShowWindow(hwnd,SW_SHOWNOACTIVATE);
        return true;
    }
};
}
