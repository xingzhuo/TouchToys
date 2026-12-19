#pragma once
#include "audio_watch.h"
#include "media_source.h"
#include "../ipc/ui_runtime.h"
#include "checked_user_security.h"
#include <atomic>
#include <winrt/Windows.System.Power.h>
namespace touchtoys::app {
// One visible UI client, same session/user pipe admission. Native callbacks
// only post a coalesced owner wake; the client waits on a separate kernel event.
class UiCenterEvents {
    winrt::handle event_,process_;
    PTP_WAIT wait_{};
    HWND owner_{};
    DWORD pid_{};
    GUID token_{};
    uint8_t pending_{};
    bool starting_{},stopping_{},fault_{};
    std::atomic_bool exitPostFault_{};
    std::shared_ptr<CenterWake> wake_;
    AudioWatch audio_;
    MediaSource media_;
    using PowerInterface=winrt::Windows::System::Power::IPowerManagerStatics;
    CheckedSubscription<PowerInterface,&winrt::impl::abi_t<PowerInterface>::remove_EnergySaverStatusChanged> energy_;
    static void CALLBACK Exited(PTP_CALLBACK_INSTANCE,void* context,PTP_WAIT,TP_WAIT_RESULT)noexcept{
        auto* self=static_cast<UiCenterEvents*>(context);
        // owner_ remains valid until Stop drains the wait callbacks.
        if(!PostMessageW(self->owner_,ExitMessage,0,0))
            self->exitPostFault_.store(true,std::memory_order_release);
    }
    static std::wstring Name(const GUID& token){
        wchar_t id[40]{};StringFromGUID2(token,id,40);
        return std::wstring(L"Local\\TouchToys.Center.Events.")+id;
    }
    void CloseChecked(winrt::handle& value)noexcept{
        if(value&&!CloseHandle(value.detach()))fault_=true;
    }
    void Notify(uint8_t flags)noexcept{
        if(!event_||stopping_)return;
        pending_|=flags;
        if(!SetEvent(event_.get()))fault_=true;
    }
public:
    static constexpr UINT Message=WM_APP+120,ExitMessage=WM_APP+121;
    bool Active()const noexcept{return bool(event_);}
    bool Matches(GUID token,DWORD pid)const noexcept{return Active()&&pid==pid_&&InlineIsEqualGUID(token,token_)&&WaitForSingleObject(process_.get(),0)==WAIT_TIMEOUT;}
    bool Confirmed()const noexcept{return !starting_&&!stopping_&&!fault_&&!exitPostFault_.load(std::memory_order_acquire)&&!event_&&!process_&&!wait_&&!wake_&&!owner_&&!pid_&&!pending_&&audio_.StopConfirmed()&&media_.StopConfirmed()&&energy_.Confirmed();}
    void Stop()noexcept{
        if(stopping_)return;
        stopping_=true;
        if(wake_&&!wake_->Close())fault_=true;
        audio_.Stop();media_.Stop();energy_.Reset();
        if(wait_){SetThreadpoolWait(wait_,nullptr,nullptr);WaitForThreadpoolWaitCallbacks(wait_,TRUE);CloseThreadpoolWait(wait_);wait_=nullptr;}
        // Wake a client waiting during revocation, which will fail its token read.
        if(event_&&!SetEvent(event_.get()))fault_=true;
        CloseChecked(event_);CloseChecked(process_);wake_.reset();owner_=nullptr;pid_=0;token_={};pending_=0;
        stopping_=false;
    }
    ~UiCenterEvents(){Stop();}
    std::optional<ipc::UiRuntimeReply> Start(HWND hwnd,DWORD pid,AsyncDrain& drain,const ipc::UiRuntimeMailbox::Request& request){
        if(Active()||starting_||stopping_||fault_||!Confirmed()||!pid||!request.Live())return {};
        starting_=true;struct Starting{bool& flag;~Starting(){flag=false;}} starting{starting_};
        DWORD session{},ours{};
        if(!ProcessIdToSessionId(pid,&session)||!ProcessIdToSessionId(GetCurrentProcessId(),&ours)||session!=ours)return {};
        process_.attach(OpenProcess(SYNCHRONIZE,FALSE,pid));
        if(!process_||WaitForSingleObject(process_.get(),0)!=WAIT_TIMEOUT){Stop();return {};}
        try{
            winrt::check_hresult(CoCreateGuid(&token_));
            {
                CheckedUserSecurity security(fault_);
                auto sa=security.Build();
                auto name=Name(token_);
                SetLastError(ERROR_SUCCESS);
                auto created=CreateEventW(&sa,FALSE,FALSE,name.c_str());
                const auto createError=GetLastError();
                event_.attach(created);
                // Never signal an existing event belonging to another subscription.
                if(createError==ERROR_ALREADY_EXISTS)CloseChecked(event_);
            } // Checked release also runs before the catch path on exceptions.
            if(fault_||!event_){Stop();return {};}
            owner_=hwnd;pid_=pid;
            wait_=CreateThreadpoolWait(Exited,this,nullptr);
            if(!wait_){Stop();return {};}
            SetThreadpoolWait(wait_,process_.get(),nullptr);
            wake_=std::make_shared<CenterWake>(Message);wake_->Attach(hwnd);
            audio_.Start(wake_,drain);
            if(!request.Live()||!Active()){Stop();return {};}
            media_.Start(wake_,drain);
            if(!request.Live()||!Active()){Stop();return {};}
            try{
                auto wake=wake_;
                auto source=winrt::get_activation_factory<winrt::Windows::System::Power::PowerManager,PowerInterface>();
                if(wake_==wake&&Active()&&request.Live()){
                    energy_.Subscribe(std::move(source),[wake,&drain](const auto& iface){
                        return iface.EnergySaverStatusChanged(TrackedCallback(drain,[wake](auto const&,auto const&){wake->Signal(CenterPowerChanged);}));
                    });
                }
            }catch(...){}
            if(!request.Live()||!Active()||WaitForSingleObject(process_.get(),0)!=WAIT_TIMEOUT){Stop();return {};}
            Notify(7);
            if(fault_||exitPostFault_.load(std::memory_order_acquire)){Stop();return {};}
            ipc::UiRuntimeReply reply(1);reply.token=token_;return reply;
        }catch(...){Stop();return {};}
    }
    bool OnExit()noexcept{if(process_&&WaitForSingleObject(process_.get(),0)==WAIT_OBJECT_0){Stop();return true;}return false;}
    void OnWake()noexcept{
        auto wake=wake_;if(!Active()||!wake)return;
        auto flags=wake->Take();
        if(flags&CenterOutputChanged)audio_.BindOutput();
        if(wake_!=wake||!Active())return;
        if(flags&(CenterMediaChanged|CenterArtworkChanged))media_.Refresh(nullptr);
        if(wake_!=wake||!Active())return;
        uint8_t changes=0;
        if(flags&(CenterVolumeChanged|CenterOutputChanged))changes|=1;
        if(flags&(CenterMediaChanged|CenterArtworkChanged))changes|=2;
        if(flags&CenterPowerChanged)changes|=4;
        if(changes)Notify(changes);
    }
    void PowerChanged()noexcept{Notify(4);}
    uint8_t Take(GUID token,DWORD pid)noexcept{
        if(!Matches(token,pid))return 0;
        return std::exchange(pending_,uint8_t(0));
    }
};
}