#pragma once
#include "../app/settings_recovery.h"
#include "../app/text.h"
#include "../input/desktop_gate.h"
#include <shobjidl.h>
#include "../app/modal_cancellation.h"
namespace touchtoys::ui {
inline std::optional<std::filesystem::path> PickSettingsFile(HWND owner,bool save){
    try{
        winrt::com_ptr<IFileDialog> dialog;
        if(FAILED(CoCreateInstance(save?CLSID_FileSaveDialog:CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(dialog.put()))))return {};
        FILEOPENDIALOGOPTIONS flags{};
        if(FAILED(dialog->GetOptions(&flags))||FAILED(dialog->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR|FOS_NODEREFERENCELINKS|(save?0:FOS_FILEMUSTEXIST))))return {};
        const COMDLG_FILTERSPEC types[]{{L"TouchToys JSON",L"*.json"}};
        if(FAILED(dialog->SetFileTypes(1,types))||FAILED(dialog->SetDefaultExtension(L"json")))return {};
        if(save&&FAILED(dialog->SetFileName(L"TouchToys-settings.json")))return {};
        if(FAILED(app::ShowCancelableFileDialog(dialog.get(),owner)))return {};
        winrt::com_ptr<IShellItem> item;if(FAILED(dialog->GetResult(item.put())))return {};
        PWSTR raw{};if(FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&raw))||!raw)return {};
        struct Free{PWSTR p;~Free(){CoTaskMemFree(p);}} free{raw};
        std::filesystem::path path(raw);
        if(CompareStringOrdinal(path.extension().c_str(),-1,L".json",-1,TRUE)!=CSTR_EQUAL)return {};
        auto drive=path.root_path().wstring();if(GetDriveTypeW(drive.c_str())!=DRIVE_FIXED)return {};
        return path;
    }catch(...){return {};}
}
inline std::optional<std::string> ReadSettingsImport(const std::filesystem::path& path){
    winrt::handle file{CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
    if(file.get()==INVALID_HANDLE_VALUE){file.detach();return {};}
    BY_HANDLE_FILE_INFORMATION info{};LARGE_INTEGER size{};
    if(!GetFileInformationByHandle(file.get(),&info)||info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)||
        GetFileType(file.get())!=FILE_TYPE_DISK||!GetFileSizeEx(file.get(),&size)||size.QuadPart<=0||size.QuadPart>8*1024*1024)return {};
    std::string raw(size_t(size.QuadPart),'\0');DWORD n{};
    if(!ReadFile(file.get(),raw.data(),DWORD(raw.size()),&n,nullptr)||n!=raw.size())return {};
    char extra{};if(!ReadFile(file.get(),&extra,1,&n,nullptr)||n!=0)return {};
    return app::ValidateNativeImport(raw);
}
// Create-only: cannot overwrite the live settings, lock, an existing backup, or any other file.
inline bool ExportSettingsFile(const std::filesystem::path& path,std::string_view raw){
    if(raw.empty()||raw.size()>8u*1024*1024)return false;
    winrt::handle file{CreateFileW(path.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
    if(file.get()==INVALID_HANDLE_VALUE){file.detach();return false;}
    DWORD n{};bool ok=WriteFile(file.get(),raw.data(),DWORD(raw.size()),&n,nullptr)&&n==raw.size()&&FlushFileBuffers(file.get());
    if(!ok){FILE_DISPOSITION_INFO disposition{TRUE};SetFileInformationByHandle(file.get(),FileDispositionInfo,&disposition,sizeof(disposition));}
    return ok;
}
}