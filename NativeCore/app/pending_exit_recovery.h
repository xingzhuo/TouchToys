#pragma once
#include "resident_release_readback.h"
#include <tlhelp32.h>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>

namespace touchtoys::app {
// Feature admission recovery, including same-session exits. Never manufacture a handoff ACK.
// Exact legacy v1 is recoverable with independent exclusive admission checks; unknown/damaged records remain blocking.
enum class PendingRecovery { Recovered, NoRecord, InvalidRecord, Ready, OwnerPresent, RestorePending, ArchiveFailed };
struct RecoveryRecord { uint64_t predecessor{}, predecessorCreated{}, writer{}, writerCreated{}, session{}, recorded{}; };
inline bool ParseRecoveryRecord(std::string_view s,RecoveryRecord& r) noexcept {
    constexpr std::string_view header="TouchToys supervised feature exit unconfirmed v2\n";
    if(!s.starts_with(header))return false;
    s.remove_prefix(header.size());
    auto field=[&](std::string_view key,uint64_t& value){
        if(!s.starts_with(key))return false;
        s.remove_prefix(key.size());
        const auto end=s.find('\n');if(end==s.npos||end==0)return false;
        const auto result=std::from_chars(s.data(),s.data()+end,value);
        if(result.ec!=std::errc{}||result.ptr!=s.data()+end)return false;
        s.remove_prefix(end+1);return true;
    };
    return field("predecessorPid=",r.predecessor)&&field("predecessorCreated=",r.predecessorCreated)&&
        field("writerPid=",r.writer)&&field("writerCreated=",r.writerCreated)&&field("session=",r.session)&&
        field("recorded=",r.recorded)&&s.empty()&&r.predecessor&&r.predecessor<=MAXDWORD&&r.writer&&r.writer<=MAXDWORD&&
        r.session&&r.session<MAXDWORD&&r.predecessorCreated&&r.writerCreated&&
        r.recorded>=r.predecessorCreated&&r.recorded>=r.writerCreated;
}
inline uint64_t RecoveryTicks(FILETIME t) noexcept {return (uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;}
struct RecoveryHandle {
    HANDLE h{};
    explicit RecoveryHandle(HANDLE value=nullptr):h(value){}
    ~RecoveryHandle(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
    RecoveryHandle(const RecoveryHandle&)=delete;
    RecoveryHandle& operator=(const RecoveryHandle&)=delete;
    explicit operator bool()const noexcept{return h&&h!=INVALID_HANDLE_VALUE;}
};
inline bool RecoveryProcessesAbsent() noexcept {
    RecoveryHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    if(!snap)return false;
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    if(!Process32FirstW(snap.h,&entry))return false;
    do {
        if(entry.th32ProcessID==GetCurrentProcessId())continue;
        if(_wcsnicmp(entry.szExeFile,L"TouchToys",9)==0||_wcsnicmp(entry.szExeFile,L"TouchAssistant",14)==0)return false;
    }while(Process32NextW(snap.h,&entry));
    return GetLastError()==ERROR_NO_MORE_FILES;
}
inline bool RecoveryIdentityGone(uint64_t pid,uint64_t created) noexcept {
    RecoveryHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,static_cast<DWORD>(pid)));
    if(!process)return GetLastError()==ERROR_INVALID_PARAMETER;
    FILETIME creation{},exit{},kernel{},user{};
    if(!GetProcessTimes(process.h,&creation,&exit,&kernel,&user))return false;
    return RecoveryTicks(creation)!=created||WaitForSingleObject(process.h,0)==WAIT_OBJECT_0;
}
// Exclusive marker handle; rename the very same file, never overwrite an archive.
inline PendingRecovery InspectPendingRecord(const std::filesystem::path& marker,bool archive) {
    RecoveryHandle file(CreateFileW(marker.c_str(),GENERIC_READ|DELETE,0,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!file)return GetLastError()==ERROR_FILE_NOT_FOUND?PendingRecovery::NoRecord:PendingRecovery::OwnerPresent;
    BY_HANDLE_FILE_INFORMATION info{};char bytes[384]{};DWORD n{};
    if(!GetFileInformationByHandle(file.h,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||
        info.nFileSizeHigh||!info.nFileSizeLow||info.nFileSizeLow>=sizeof(bytes)||
        !ReadFile(file.h,bytes,sizeof(bytes),&n,nullptr)||n!=info.nFileSizeLow)return PendingRecovery::InvalidRecord;
    RecoveryRecord record{};
    const std::string_view content(bytes,n);
    const bool legacy=content=="TouchToys supervised feature exit unconfirmed v1\n";
    if(!legacy&&!ParseRecoveryRecord(content,record))return PendingRecovery::InvalidRecord;
    if(!legacy&&(!RecoveryIdentityGone(record.predecessor,record.predecessorCreated)||
        !RecoveryIdentityGone(record.writer,record.writerCreated)))return PendingRecovery::OwnerPresent;
    if(!archive)return PendingRecovery::Ready;
    const auto destination=marker.wstring()+L".recovered-"+(legacy?L"legacy-v1-"+std::to_wstring(RecoveryTicks(info.ftLastWriteTime)):std::to_wstring(record.recorded));
    const auto length=destination.size()*sizeof(wchar_t);
    std::vector<unsigned char> buffer(offsetof(FILE_RENAME_INFO,FileName)+length+sizeof(wchar_t));
    auto* rename=reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    rename->ReplaceIfExists=FALSE;rename->RootDirectory=nullptr;rename->FileNameLength=static_cast<DWORD>(length);
    std::memcpy(rename->FileName,destination.data(),length);
    if(!SetFileInformationByHandle(file.h,FileRenameInfo,rename,static_cast<DWORD>(buffer.size())))return PendingRecovery::ArchiveFailed;
    return PendingRecovery::Recovered;
}
// Presence of known recovery artifacts selects a route, never clearance.
// Unknown/malformed or inaccessible files still fail existing admission checks.
inline bool NeedsFeatureAdmissionRecovery(const std::filesystem::path& base) noexcept {
    try{
        const auto marker=base/L"TouchToys.supervisor-pending-exit.v1";
        const auto attrs=GetFileAttributesW(marker.c_str());
        return attrs!=INVALID_FILE_ATTRIBUTES||GetLastError()!=ERROR_FILE_NOT_FOUND||
            !ResidentRestoreJournalsClear(base/L"TouchAssistant");
    }catch(...){return true;}
}
// Called only by the signed feature host AFTER its ordinary instance,
// edge-owner and exclusive settings writer have been acquired, BEFORE
// starting input services. Core never calls this function.
inline PendingRecovery RecoverAtFeatureAdmission(const std::filesystem::path& base,bool complete) noexcept {
    try{
        const auto marker=base/L"TouchToys.supervisor-pending-exit.v1";
        const auto attrs=GetFileAttributesW(marker.c_str());
        const bool missing=attrs==INVALID_FILE_ATTRIBUTES;
        if(missing&&GetLastError()!=ERROR_FILE_NOT_FOUND)return PendingRecovery::InvalidRecord;
        const bool clear=ResidentRestoreJournalsClear(base/L"TouchAssistant");
        // Ordinary crashes may leave per-resource journals without a handoff marker.
        if(missing&&clear)return PendingRecovery::NoRecord;
        if(!RecoveryProcessesAbsent())return PendingRecovery::OwnerPresent;
        if(complete&&!clear)return PendingRecovery::RestorePending;
        if(missing)return PendingRecovery::Ready;
        return InspectPendingRecord(marker,complete);
    }catch(...){return PendingRecovery::ArchiveFailed;}
}
}