#pragma once
#include "tablet_volume_signals.h"
#include <array>
#include <algorithm>
#include <string_view>
namespace touchtoys::input {
// Status events are separate from the three command events, so a process
// exit without a final restoration acknowledgment never counts as success.
enum class TabletLeaseStatus : unsigned { Ready,Blocked,Restored,Failed,RestoreFailed };
inline constexpr std::array<std::wstring_view,5> TabletLeaseStatusNames{L"ready",L"blocked",L"restored",L"failed",L"restore-failed"};
inline bool ValidTabletLeaseToken(std::wstring_view token)noexcept{
    return token.size()==32&&std::all_of(token.begin(),token.end(),[](wchar_t c){return (c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f')||(c>=L'A'&&c<=L'F');});
}
class TabletLeaseStatusEvents {
    std::array<HANDLE,5> events_{};
    mutable bool fault_{};
public:
    TabletLeaseStatusEvents()=default;
    TabletLeaseStatusEvents(const TabletLeaseStatusEvents&)=delete;
    ~TabletLeaseStatusEvents(){Close();}
    bool Close()noexcept{for(auto& e:events_)if(e){if(!CloseHandle(e))fault_=true;e=nullptr;}return !fault_;}
    bool Open(std::wstring_view token,bool create){
        if(!ValidTabletLeaseToken(token)||events_[0])return false;
        for(size_t i=0;i<events_.size();++i){
            const auto name=TabletVolumeSignals::Name(token,TabletLeaseStatusNames[i]);
            if(create){
                auto e=CreateEventW(nullptr,TRUE,FALSE,name.c_str());
                if(e&&GetLastError()==ERROR_ALREADY_EXISTS){CloseHandle(e);return false;}
                events_[i]=e;
            }else events_[i]=OpenEventW(EVENT_MODIFY_STATE|SYNCHRONIZE,FALSE,name.c_str());
            if(!events_[i])return false;
        }
        return true;
    }
    bool Set(TabletLeaseStatus status,bool value=true)noexcept{
        const auto i=unsigned(status);const bool ok=i<events_.size()&&events_[i]&&(value?SetEvent(events_[i]):ResetEvent(events_[i]));if(!ok)fault_=true;return ok;
    }
    bool Is(TabletLeaseStatus status)const noexcept{
        const auto i=unsigned(status);if(i>=events_.size()||!events_[i]){fault_=true;return false;}
        const auto result=WaitForSingleObject(events_[i],0);if(result!=WAIT_OBJECT_0&&result!=WAIT_TIMEOUT)fault_=true;return result==WAIT_OBJECT_0;
    }
    bool Ready()const noexcept{return !fault_&&Is(TabletLeaseStatus::Ready)&&!Is(TabletLeaseStatus::Failed)&&!Is(TabletLeaseStatus::Restored)&&!Is(TabletLeaseStatus::RestoreFailed)&&!fault_;}
    bool Restored()const noexcept{return !fault_&&Is(TabletLeaseStatus::Restored)&&!Is(TabletLeaseStatus::RestoreFailed)&&!fault_;}
    bool Healthy()const noexcept{return !fault_;}
};
}