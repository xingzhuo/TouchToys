#pragma once
#include "launcher_grid.h"
#include "launcher_edit.h"
#include "launcher_identity.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <knownfolders.h>
#include <propkey.h>
namespace touchtoys::app {
struct InstalledApp {std::wstring name,target;};
inline std::wstring InstalledAppTarget(std::wstring_view id,std::wstring_view path){
    if(AppIdValid(id))return std::wstring(AppsFolderPrefix)+std::wstring(id);
    if(LocalIconPath(path,L".exe")||LocalIconPath(path,L".lnk"))return std::wstring(path);
    return {};
}
inline bool InstalledContains(std::wstring_view value,std::wstring_view query)noexcept{
    if(query.empty())return true;
    if(query.size()>value.size())return false;
    for(size_t i=0;i+query.size()<=value.size();++i)
        if(CompareStringOrdinal(value.data()+i,int(query.size()),query.data(),int(query.size()),TRUE)==CSTR_EQUAL)return true;
    return false;
}
inline std::vector<size_t> FilterInstalled(const std::vector<InstalledApp>& apps,std::wstring_view query){
    std::vector<size_t> result;
    for(size_t i=0;i<apps.size();++i)if(InstalledContains(apps[i].name,query)||InstalledContains(apps[i].target,query))result.push_back(i);
    return result;
}
struct InstalledAppsJob {
    std::atomic_bool cancelled{},done{};
    std::vector<InstalledApp> apps;
    bool incomplete{},success{};
    bool Live()const noexcept{return !cancelled.load();}
    bool Done()const noexcept{return done.load(std::memory_order_acquire);}
};
inline std::wstring ShellString(IShellItem2* item,bool identity){
    PWSTR raw{};
    HRESULT hr=identity?item->GetString(PKEY_AppUserModel_ID,&raw):item->GetDisplayName(SIGDN_FILESYSPATH,&raw);
    struct Free{PWSTR p;~Free(){CoTaskMemFree(p);}} free{raw};
    return SUCCEEDED(hr)&&raw?std::wstring(raw):std::wstring{};
}
inline void EnumerateInstalled(InstalledAppsJob& job){
    winrt::com_ptr<IShellItem> root;
    winrt::com_ptr<IShellFolder> folder;
    winrt::com_ptr<IEnumIDList> items;
    if(FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder,KF_FLAG_DEFAULT,nullptr,IID_PPV_ARGS(root.put())))||
       FAILED(root->BindToHandler(nullptr,BHID_SFObject,IID_PPV_ARGS(folder.put())))||
       FAILED(folder->EnumObjects(nullptr,SHCONTF_FOLDERS|SHCONTF_NONFOLDERS,items.put()))||!items)return;
    PIDLIST_ABSOLUTE parent{};
    if(FAILED(SHGetIDListFromObject(root.get(),&parent))||!parent)return;
    struct ParentFree{PIDLIST_ABSOLUTE p;~ParentFree(){CoTaskMemFree(p);}} parentFree{parent};
    for(unsigned scanned=0;job.Live();++scanned){
        if(scanned>=4096||job.apps.size()>=2048){job.incomplete=true;break;}
        PITEMID_CHILD pidl{};ULONG fetched{};
        HRESULT hr=items->Next(1,&pidl,&fetched);
        struct Free{PITEMID_CHILD p;~Free(){CoTaskMemFree(p);}} free{pidl};
        if(hr==S_FALSE)break;
        if(FAILED(hr)||!pidl||fetched!=1){job.incomplete=true;break;}
        winrt::com_ptr<IShellItem2> item;
        if(FAILED(SHCreateItemWithParent(parent,folder.get(),pidl,IID_PPV_ARGS(item.put()))))continue;
        PWSTR raw{};hr=item->GetDisplayName(SIGDN_NORMALDISPLAY,&raw);
        struct TextFree{PWSTR p;~TextFree(){CoTaskMemFree(p);}} nameFree{raw};
        if(FAILED(hr)||!raw)continue;
        auto name=LauncherText(raw,256);
        auto target=InstalledAppTarget(ShellString(item.get(),true),ShellString(item.get(),false));
        if(name.empty()||target.empty())continue;
        if(std::any_of(job.apps.begin(),job.apps.end(),[&](const auto& existing){return InstalledTargetEqual(existing.target,target);}))continue;
        job.apps.push_back({std::move(name),std::move(target)});
    }
    std::stable_sort(job.apps.begin(),job.apps.end(),[](const auto& a,const auto& b){
        auto comparison=CompareStringOrdinal(a.name.c_str(),-1,b.name.c_str(),-1,TRUE);
        if(comparison==CSTR_EQUAL)return a.target<b.target;
        return comparison==CSTR_LESS_THAN;
    });
    job.success=job.Live();
}
inline bool StartInstalledApps(WaitableJobThread& worker,std::shared_ptr<InstalledAppsJob> job)noexcept{
    // A cancelled but blocked shell enumeration still owns the only slot.
    if(!worker.Reap())return false;
    return worker.Start([job]() noexcept{
            const auto hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
            if(SUCCEEDED(hr)){
                try{EnumerateInstalled(*job);}catch(...){job->success=false;}
                CoUninitialize();
            }
            job->done.store(true,std::memory_order_release);
        });
}
}