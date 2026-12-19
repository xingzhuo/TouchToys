#pragma once
#include "default_activation.h"
#include "settings_write_store.h"
namespace touchtoys::app {
enum class DormantModeWriteResult {Rejected,Applied,Unconfirmed};
// Same cooperating exclusive writer as the original SettingsStore, acquired
// only for this explicit command. Never create or initialize settings.
template<class Safe>
DormantModeWriteResult DisableDormantTabletMode(const std::filesystem::path& file,Safe&& safe)noexcept{
    using R=DormantModeWriteResult;
    try{
        if(!safe()||ReadDefaultRoute(file,true,true)!=DefaultRoute::TabletCore)return R::Rejected;
        auto lock=file;lock+=L".writer.lock";
        HANDLE h=CreateFileW(lock.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(h==INVALID_HANDLE_VALUE)return R::Rejected;
        struct Close{HANDLE h;~Close(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
            bool Finish(){return CloseHandle(std::exchange(h,INVALID_HANDLE_VALUE))!=FALSE;}} close{h};
        BY_HANDLE_FILE_INFORMATION info{};
        if(GetFileType(h)!=FILE_TYPE_DISK||!GetFileInformationByHandle(h,&info)||
            (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))||
            !safe()||ReadDefaultRoute(file,true,true)!=DefaultRoute::TabletCore)return R::Rejected;
        SettingsWriteStore store(file);
        auto expected=store.Snapshot();
        if(ParseCoreTabletSetting(expected)!=CoreTabletSetting::Enabled)return R::Rejected;
        using namespace winrt::Windows::Data::Json;
        auto bytes=std::string_view(expected);
        if(bytes.starts_with("\xEF\xBB\xBF"))bytes.remove_prefix(3);
        auto root=JsonObject::Parse(winrt::to_hstring(bytes));
        root.SetNamedValue(L"RunOnlyInTabletMode",JsonValue::CreateBooleanValue(false));
        if(!safe())return R::Rejected;
        if(store.Commit(expected,winrt::to_string(root.Stringify()))!=SettingsWriteStore::Result::Applied)return R::Unconfirmed;
        const bool readback=ReadCoreTabletSetting(file)==CoreTabletSetting::Disabled;
        return close.Finish()&&readback?R::Applied:R::Unconfirmed;
    }catch(...){return R::Unconfirmed;}
}
}
