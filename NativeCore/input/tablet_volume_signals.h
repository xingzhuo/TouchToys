#pragma once
#include <windows.h>
#include <objbase.h>
#include <string>
namespace touchtoys::input {
// Native client half of the existing VolumeHelper.ps1 lease. Does not launch
// or elevate a process, and cannot disable/enable any device by itself.
class TabletVolumeSignals {
    HANDLE stop_{},pause_{},pulse_{};
    std::wstring token_;
    bool stopped_{},fault_{};
    static HANDLE UniqueEvent(const std::wstring& name,bool manual)noexcept{
        auto event=CreateEventW(nullptr,manual,FALSE,name.c_str());
        if(event&&GetLastError()==ERROR_ALREADY_EXISTS){CloseHandle(event);return nullptr;}
        return event;
    }
public:
    TabletVolumeSignals()=default;
    TabletVolumeSignals(const TabletVolumeSignals&)=delete;
    ~TabletVolumeSignals(){Close();}
    bool Close()noexcept{Stop();for(auto h:{&stop_,&pause_,&pulse_})if(*h){if(!CloseHandle(*h))fault_=true;*h=nullptr;}return !fault_;}
    static std::wstring Name(std::wstring_view token,std::wstring_view kind){
        return std::wstring(L"Local\\TTTablet-")+std::wstring(token)+L"-"+std::wstring(kind);
    }
    bool Open(){
        if(stop_||pause_||pulse_||stopped_)return false;
        GUID guid{};if(FAILED(CoCreateGuid(&guid)))return false;
        wchar_t text[40]{};if(!StringFromGUID2(guid,text,40))return false;
        for(auto c:text)if(c&&c!=L'{'&&c!=L'}'&&c!=L'-')token_.push_back(c);
        if(token_.size()!=32)return false;
        stop_=UniqueEvent(Name(token_,L"stop"),true);
        pause_=UniqueEvent(Name(token_,L"pause"),true);
        pulse_=UniqueEvent(Name(token_,L"pulse"),false);
        return Ready();
    }
    const std::wstring& Token()const noexcept{return token_;}
    bool Ready()const noexcept{return stop_&&pause_&&pulse_&&!stopped_&&!fault_;}
    bool Update(bool block,bool healthy)noexcept{
        if(!Ready())return false;
        if(!healthy){Stop();return false;}
        const bool ok=(block?SetEvent(pause_):ResetEvent(pause_))&&SetEvent(pulse_);
        if(!ok){fault_=true;Stop();}return ok;
    }
    bool Healthy()const noexcept{return !fault_;}
    void Stop()noexcept{
        stopped_=true;
        if(pause_&&!ResetEvent(pause_))fault_=true;
        if(stop_&&!SetEvent(stop_))fault_=true;
    }
};
enum class TabletHelperStatus { Starting,Ready,Blocked,Restored,Rejected,Failed,RestoreFailed,Unknown };
inline TabletHelperStatus ParseTabletHelperStatus(std::wstring_view text)noexcept{
    while(!text.empty()&&(text.back()==L'\r'||text.back()==L'\n'||text.back()==L' '))text.remove_suffix(1);
    if(text==L"Starting")return TabletHelperStatus::Starting;
    if(text==L"Ready")return TabletHelperStatus::Ready;
    if(text==L"Blocked")return TabletHelperStatus::Blocked;
    if(text==L"Restored")return TabletHelperStatus::Restored;
    if(text==L"Rejected")return TabletHelperStatus::Rejected;
    if(text==L"RestoreFailed")return TabletHelperStatus::RestoreFailed;
    if(text.starts_with(L"Error:"))return TabletHelperStatus::Failed;
    return TabletHelperStatus::Unknown;
}
inline bool TabletHelperReady(TabletHelperStatus status,bool ownerAlive,bool processAlive)noexcept{
    return ownerAlive&&processAlive&&(status==TabletHelperStatus::Ready||status==TabletHelperStatus::Blocked);
}
}