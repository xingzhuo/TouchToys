#pragma once
#include <windows.h>
#include "core_tablet_json.h"
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

namespace touchtoys::app {
// Open a single immutable read snapshot. Deny concurrent in-place writers
// during the bounded read, but allow atomic rename/delete by the sole writer.
// No file is ever created, repaired, or rewritten here.
template<class Parser>
inline CoreTabletSetting ReadCoreSettingSnapshot(const std::filesystem::path& file,Parser parse)noexcept{
    try{
        HANDLE raw=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(raw==INVALID_HANDLE_VALUE)return CoreTabletSetting::Unavailable;
        struct Close{HANDLE h;~Close(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}bool Finish(){const auto value=std::exchange(h,INVALID_HANDLE_VALUE);return CloseHandle(value)!=FALSE;}} close{raw};
        BY_HANDLE_FILE_INFORMATION info{};
        if(GetFileType(raw)!=FILE_TYPE_DISK||!GetFileInformationByHandle(raw,&info)||
            (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))||
            info.nFileSizeHigh||!info.nFileSizeLow||info.nFileSizeLow>CoreSettingsMaxBytes)return CoreTabletSetting::Unavailable;
        // A bounded, dedicated snapshot is returned to the OS after every read.
        // Avoid retaining a configuration-sized allocation in the resident CRT heap.
        struct Snapshot {
            void* data;
            ~Snapshot(){if(data)VirtualFree(data,0,MEM_RELEASE);}
            bool Finish(){
                if(!VirtualFree(data,0,MEM_RELEASE))return false;
                data=nullptr;return true;
            }
        } bytes{VirtualAlloc(nullptr,info.nFileSizeLow,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)};
        DWORD got{};
        if(!bytes.data||!ReadFile(raw,bytes.data,info.nFileSizeLow,&got,nullptr)||got!=info.nFileSizeLow)
            return CoreTabletSetting::Unavailable;
        if(!close.Finish())return CoreTabletSetting::Unavailable;
        const auto setting=parse(std::string_view(static_cast<const char*>(bytes.data),got));
        return bytes.Finish()?setting:CoreTabletSetting::Unavailable;
    }catch(...){return CoreTabletSetting::Unavailable;}
}
inline CoreTabletSetting ReadCoreTabletSetting(const std::filesystem::path& file)noexcept{
    return ReadCoreSettingSnapshot(file,ParseCoreTabletSetting);
}
inline bool ReadModeSwitchNotifications(const std::filesystem::path& file)noexcept{
    return ReadCoreSettingSnapshot(file,ParseModeSwitchNotifications)==CoreTabletSetting::Enabled;
}
// Consumed only by the admitted Dormant observer. Preference off also
// consumes it, so enabling notifications later cannot replay a transfer.
inline bool ConsumeDormantModeNotice(bool& livePredecessorExited,bool enabled)noexcept{
    return std::exchange(livePredecessorExited,false)&&enabled;
}
// Owner thread only. Two kernel directory-change handles, no worker, timer,
// reload pipe, or directory creation. The caller waits alongside its HWND
// and process events. Rearm BEFORE reading so replacements cannot be missed.
class CoreConfigWatch {
    std::filesystem::path path_;
    HANDLE change_=INVALID_HANDLE_VALUE,parent_=INVALID_HANDLE_VALUE;
    BY_HANDLE_FILE_INFORMATION identity_{};
    bool fault_{};
    unsigned reads_{};
    CoreTabletSetting cached_=CoreTabletSetting::Unavailable;
    static bool Identity(const std::filesystem::path& dir,BY_HANDLE_FILE_INFORMATION& info)noexcept{
        HANDLE h=CreateFileW(dir.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(h==INVALID_HANDLE_VALUE)return false;
        const bool ok=GetFileInformationByHandle(h,&info)&& (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT);
        const bool closed=CloseHandle(h)!=FALSE;return ok&&closed;
    }
    bool SameDirectory()const noexcept{
        try{BY_HANDLE_FILE_INFORMATION current{};
            return Identity(path_.parent_path(),current)&&current.dwVolumeSerialNumber==identity_.dwVolumeSerialNumber&&
                current.nFileIndexHigh==identity_.nFileIndexHigh&&current.nFileIndexLow==identity_.nFileIndexLow;
        }catch(...){return false;}
    }
    static bool Rearm(HANDLE h)noexcept{
        const auto ready=WaitForSingleObject(h,0);
        return ready==WAIT_TIMEOUT||(ready==WAIT_OBJECT_0&&FindNextChangeNotification(h));
    }
public:
    explicit CoreConfigWatch(std::filesystem::path path):path_(std::move(path)){}
    CoreConfigWatch(const CoreConfigWatch&)=delete;
    ~CoreConfigWatch(){if(change_!=INVALID_HANDLE_VALUE)FindCloseChangeNotification(change_);if(parent_!=INVALID_HANDLE_VALUE)FindCloseChangeNotification(parent_);}
    bool Start()noexcept{
        if(change_!=INVALID_HANDLE_VALUE||parent_!=INVALID_HANDLE_VALUE||fault_)return false;
        try{
            auto dir=path_.parent_path();
            if(dir.empty()||dir.parent_path().empty()||!Identity(dir,identity_))return false;
            parent_=FindFirstChangeNotificationW(dir.parent_path().c_str(),FALSE,FILE_NOTIFY_CHANGE_DIR_NAME);
            if(parent_==INVALID_HANDLE_VALUE)return false;
            change_=FindFirstChangeNotificationW(dir.c_str(),FALSE,FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_LAST_WRITE|
                FILE_NOTIFY_CHANGE_SIZE|FILE_NOTIFY_CHANGE_ATTRIBUTES);
            if(change_==INVALID_HANDLE_VALUE||!SameDirectory()){fault_=true;return false;}
            return true;
        }catch(...){return false;}
    }
    HANDLE Event()const noexcept{return !fault_&&change_!=INVALID_HANDLE_VALUE?change_:nullptr;}
    HANDLE ParentEvent()const noexcept{return Event()&&parent_!=INVALID_HANDLE_VALUE?parent_:nullptr;}
    unsigned Reads()const noexcept{return reads_;}
    bool Changed()const noexcept{
        return !Event()||WaitForSingleObject(Event(),0)!=WAIT_TIMEOUT||
            !ParentEvent()||WaitForSingleObject(ParentEvent(),0)!=WAIT_TIMEOUT;
    }
    // Only the notification path may reuse a stable snapshot. Explicit
    // refresh (initial admission, new launch, write/exit) always reads.
    CoreTabletSetting RefreshNotification()noexcept{
        if((cached_!=CoreTabletSetting::Enabled&&cached_!=CoreTabletSetting::Disabled)||!Event()||!ParentEvent())return Refresh();
        if(WaitForSingleObject(change_,0)!=WAIT_TIMEOUT||WaitForSingleObject(parent_,0)!=WAIT_OBJECT_0)return Refresh();
        // An unrelated sibling directory change cannot modify our file.
        // Rearm first; verify the exact watched directory, then recheck both
        // signals. Any file change/race/failure takes the full snapshot path.
        if(!Rearm(parent_)||!SameDirectory()){fault_=true;cached_=CoreTabletSetting::Unavailable;return cached_;}
        if(WaitForSingleObject(change_,0)!=WAIT_TIMEOUT||WaitForSingleObject(parent_,0)!=WAIT_TIMEOUT)return Refresh();
        return cached_;
    }
    CoreTabletSetting Refresh()noexcept{
        cached_=CoreTabletSetting::Unavailable;
        if(!Event()||!ParentEvent())return CoreTabletSetting::Unavailable;
        if(!Rearm(change_)||!Rearm(parent_)||!SameDirectory()){fault_=true;return CoreTabletSetting::Unavailable;}
        ++reads_;
        auto setting=ReadCoreTabletSetting(path_);
        if(!SameDirectory()){fault_=true;return CoreTabletSetting::Unavailable;}
        const auto ready=WaitForSingleObject(change_,0),parentReady=WaitForSingleObject(parent_,0);
        if((ready!=WAIT_TIMEOUT&&ready!=WAIT_OBJECT_0)||(parentReady!=WAIT_TIMEOUT&&parentReady!=WAIT_OBJECT_0)){
            fault_=true;return CoreTabletSetting::Unavailable;
        }
        if(ready==WAIT_OBJECT_0||parentReady==WAIT_OBJECT_0)return CoreTabletSetting::Pending;
        cached_=setting;
        return setting;
    }
};
}
