#pragma once
#include <windows.h>
#include <filesystem>
#include <array>
#include <string_view>

namespace touchtoys::app {
// Independent successor-side readback AFTER exact predecessor exit and ACK.
// These checks supplement, never replace, the predecessor's cleanup proof.
// No mutation, no recovery of an old journal, no waiting or forced release.
// SideEdgeSettings writes an exact two-byte empty dictionary after verified
// restoration. Accept only that closed, plain, unambiguous empty ledger;
// unknown, nonempty, locked, or malformed files remain blocking.
inline bool ResidentSideEdgeLedgerEmpty(const std::filesystem::path& path) noexcept {
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    BY_HANDLE_FILE_INFORMATION info{};char bytes[3]{};DWORD n{};
    const bool ok=GetFileInformationByHandle(file,&info)&&
        !(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))&&
        info.nFileSizeHigh==0&&info.nFileSizeLow==2&&ReadFile(file,bytes,sizeof(bytes),&n,nullptr)&&
        n==2&&bytes[0]=='{'&&bytes[1]=='}';
    return CloseHandle(file)&&ok;
}
inline bool ResidentRestoreJournalsClear(const std::filesystem::path& directory) noexcept {
    try{
        const DWORD attrs=GetFileAttributesW(directory.c_str());
        if(attrs==INVALID_FILE_ATTRIBUTES||!(attrs&FILE_ATTRIBUTE_DIRECTORY)||(attrs&FILE_ATTRIBUTE_REPARSE_POINT))return false;
        constexpr std::array names{L"taskbar-restore.txt",L"taskbar-reveal-restore.txt",
            L"side-edge-restore.json",L"edge-policy-restore.txt",L"native-input-restore.json",L"touchpad-restore.json"};
        for(auto name:names){
            const auto path=directory/name;
            const auto attributes=GetFileAttributesW(path.c_str());
            if(attributes==INVALID_FILE_ATTRIBUTES){if(GetLastError()!=ERROR_FILE_NOT_FOUND)return false;continue;}
            if(std::wstring_view(name)!=L"side-edge-restore.json"||!ResidentSideEdgeLedgerEmpty(path))return false;
        }
        return true;
    }catch(...){return false;}
}
inline bool ResidentWriterAvailable(const std::filesystem::path& directory) noexcept {
    try{
        const auto path=directory/L"settings.json.writer.lock";
        const DWORD attrs=GetFileAttributesW(path.c_str());
        if(attrs==INVALID_FILE_ATTRIBUTES||(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return false;
        HANDLE writer=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(writer==INVALID_HANDLE_VALUE)return false;
        BY_HANDLE_FILE_INFORMATION info{};
        const bool plain=GetFileInformationByHandle(writer,&info)&&!(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
        return CloseHandle(writer)&&plain;
    }catch(...){return false;}
}
inline bool ResidentNamedOwnersAbsent(const wchar_t* instance,const wchar_t* input) noexcept{
    if(!instance||!input)return false;
    HANDLE owner=OpenMutexW(SYNCHRONIZE,FALSE,instance);
    if(owner){CloseHandle(owner);return false;}
    if(GetLastError()!=ERROR_FILE_NOT_FOUND)return false;
    owner=OpenEventW(SYNCHRONIZE,FALSE,input);
    if(owner){CloseHandle(owner);return false;}
    return GetLastError()==ERROR_FILE_NOT_FOUND;
}
inline bool ConfirmResidentExternalReadback(const std::filesystem::path& directory) noexcept{
    return ResidentNamedOwnersAbsent(L"Local\\TouchAssistant.3B00E537",L"Local\\TouchToys.EdgeInput.Owner.v1")&&
        ResidentRestoreJournalsClear(directory)&&ResidentWriterAvailable(directory);
}
}