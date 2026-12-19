#pragma once
#include <windows.h>
#include <filesystem>
#include <utility>
#include <cstdio>

namespace touchtoys::app {
// Crash recovery interlock, not a security boundary against the same user.
// Create and flush BEFORE starting a feature generation. No destructor or
// timeout removes it. Only an accepted clean exit or a positively verified
// no-process-created attempt can clear its own marker. Stale markers require recovery.
class SupervisorPendingExit {
    std::filesystem::path path_;
    HANDLE file_=INVALID_HANDLE_VALUE;
    bool prepared_{};
public:
    explicit SupervisorPendingExit(std::filesystem::path path):path_(std::move(path)){}
    SupervisorPendingExit(const SupervisorPendingExit&)=delete;
    SupervisorPendingExit& operator=(const SupervisorPendingExit&)=delete;
    ~SupervisorPendingExit(){if(file_!=INVALID_HANDLE_VALUE)CloseHandle(file_);}
    bool ClearForStart()const noexcept{
        if(file_!=INVALID_HANDLE_VALUE)return false;
        const auto attrs=GetFileAttributesW(path_.c_str());
        return attrs==INVALID_FILE_ATTRIBUTES&&GetLastError()==ERROR_FILE_NOT_FOUND;
    }
    // Keep the established path/interlock. A v1 record remains blocking;
    // v2 adds exact process creation time to prevent PID-reuse ambiguity.
    // Identity is diagnostic evidence, not authorization to remove a record.
    bool Begin(HANDLE predecessor=GetCurrentProcess())noexcept{
        if(!ClearForStart()||!predecessor)return false;
        const DWORD pid=GetProcessId(predecessor),writer=GetCurrentProcessId();
        FILETIME creation{},exit{},kernel{},user{},writerCreation{},writtenAt{};
        DWORD session{},writerSession{};
        if(!pid||!GetProcessTimes(predecessor,&creation,&exit,&kernel,&user)||
            !GetProcessTimes(GetCurrentProcess(),&writerCreation,&exit,&kernel,&user)||
            !ProcessIdToSessionId(pid,&session)||!ProcessIdToSessionId(writer,&writerSession)||session!=writerSession)return false;
        GetSystemTimeAsFileTime(&writtenAt);
        auto ticks=[](FILETIME t){return (static_cast<unsigned long long>(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
        char marker[384]{};
        const int size=std::snprintf(marker,sizeof(marker),
            "TouchToys supervised feature exit unconfirmed v2\npredecessorPid=%lu\npredecessorCreated=%llu\nwriterPid=%lu\nwriterCreated=%llu\nsession=%lu\nrecorded=%llu\n",
            static_cast<unsigned long>(pid),ticks(creation),static_cast<unsigned long>(writer),ticks(writerCreation),
            static_cast<unsigned long>(session),ticks(writtenAt));
        if(size<=0||size>=static_cast<int>(sizeof(marker)))return false;
        file_=CreateFileW(path_.c_str(),GENERIC_WRITE|DELETE,FILE_SHARE_READ,nullptr,CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file_==INVALID_HANDLE_VALUE)return false;
        DWORD written{};
        prepared_=WriteFile(file_,marker,static_cast<DWORD>(size),&written,nullptr)&&
            written==static_cast<DWORD>(size)&&FlushFileBuffers(file_);
        // Even if preparing failed, retain any created marker conservatively.
        return prepared_;
    }
    bool CompleteAcceptedExit()noexcept{return RemovePreparedMarker();}
    bool CancelUnstartedAttempt()noexcept{return RemovePreparedMarker();}
private:
    bool RemovePreparedMarker()noexcept{
        if(!prepared_||file_==INVALID_HANDLE_VALUE)return false;
        FILE_DISPOSITION_INFO disposition{};disposition.DeleteFile=TRUE;
        if(!SetFileInformationByHandle(file_,FileDispositionInfo,&disposition,sizeof(disposition)))return false;
        prepared_=false;
        const auto h=std::exchange(file_,INVALID_HANDLE_VALUE);
        if(!CloseHandle(h))return false;
        return ClearForStart();
    }
};
}
