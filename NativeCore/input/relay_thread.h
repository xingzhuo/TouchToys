#pragma once
#include "relay_host.h"
#include "physical_observer.h"
#include "join_within.h"
#include <mutex>
#include <memory>
#include <stdexcept>
namespace touchtoys::input {
// Cross-thread handoff only: the relay thread never calls UI or shell actions.
struct QueuedMultiAction { MultiAction action; MultiMatch match; std::optional<GesturePacket> edge; std::optional<size_t> physical; };
class RelayMailbox {
    mutable std::mutex mutex_;
    std::array<QueuedMultiAction,32> queue_{};
    bool sealed_{};
    size_t head_{},size_{};
public:
    bool Push(const MultiAction& action,MultiMatch match) {
        std::lock_guard lock(mutex_);
        if(sealed_)return false;
        if(size_ && match.phase==1) {
            auto& tail=queue_[(head_+size_-1)%queue_.size()];
            if(!tail.edge && !tail.physical && tail.match.phase==1 && tail.match.gesture==match.gesture && tail.match.fingers==match.fingers) {
                tail={action,match,{}};return true;
            }
        }
        if(size_==queue_.size()) return false;
        queue_[(head_+size_)%queue_.size()]={action,match,{}};++size_;return true;
    }
    bool PushEdge(GesturePacket packet) {
        std::lock_guard lock(mutex_);
        if(sealed_)return false;
        if(size_ && packet.phase==1) {
            auto& tail=queue_[(head_+size_-1)%queue_.size()];
            if(tail.edge && tail.edge->phase==1 && tail.edge->token==packet.token && tail.edge->edge==packet.edge) {
                tail.edge=packet;return true;
            }
        }
        if(size_==queue_.size()) return false;
        queue_[(head_+size_)%queue_.size()]={{},{},packet};++size_;return true;
    }
    std::optional<QueuedMultiAction> Pop() {
        std::lock_guard lock(mutex_);
        if(!size_) return {};
        auto result=std::move(queue_[head_]);queue_[head_]={};
        head_=(head_+1)%queue_.size();--size_;return result;
    }
    bool PushPhysical(size_t index){
        std::lock_guard lock(mutex_);
        if(sealed_||size_==queue_.size())return false;
        queue_[(head_+size_)%queue_.size()]={{},{},{},index};++size_;return true;
    }
    void Clear() {
        std::lock_guard lock(mutex_);
        for(auto& q:queue_) q={};head_=size_=0;
    }
    void Seal(){std::lock_guard lock(mutex_);sealed_=true;for(auto& q:queue_)q={};head_=size_=0;}
    bool SealedAndEmpty()const{std::lock_guard lock(mutex_);return sealed_&&!size_;}
};
enum class RelayThreadStatus { Idle,Starting,Running,Stopping,Stopped,Failed };
// Single-use worker. Start and Stop are called on the UI owner thread only.
// Failure never implies permission to re-register or that physical contacts ended.
class RelayThread {
    std::thread worker_;
    HANDLE stop_{},foregroundEvent_{},controlEvent_{};
    ForegroundMailbox foregroundMailbox_;
    std::atomic<RelayThreadStatus> status_{RelayThreadStatus::Idle};
    std::atomic<DWORD> error_{};
    std::shared_ptr<std::atomic_bool> actionPermit_=std::make_shared<std::atomic_bool>(false);
    std::atomic<size_t> pendingContacts_{};
    std::atomic_bool contactsReleased_{};
    std::atomic_bool revealTaskbar_{},showIndicator_{},suppressIndicator_{};
    RelayMailbox mailbox_;
    std::atomic_bool physicalReady_{};
    std::atomic_bool stopFault_{};
    std::mutex publicationMutex_;
    bool revoked_{};
    std::atomic_bool stopRequested_{};
    SupervisorAdmission supervisor_;
    RelayAdmission Admission()const noexcept{return {&stopRequested_,stop_,supervisor_};}
    HWND notify_{};
    // Admission, queue insertion and publication share the same lock as
    // revocation. A late producer cannot repopulate a stopped generation.
    void RevokeLocked()noexcept{
        revoked_=true;stopRequested_=true;notify_=nullptr;actionPermit_->store(false);
        mailbox_.Seal();
        if(stop_&&!SetEvent(stop_))stopFault_=true;
    }
    template<class Push> bool PublishAction(Push push)noexcept{
        std::lock_guard lock(publicationMutex_);
        if(revoked_||!Admission().Open())return true; // intentional late drop
        try{if(push()&&notify_&&PostMessageW(notify_,ActionMessage,0,0))return true;}catch(...){}
        stopFault_=true;RevokeLocked();return false;
    }
    void PublishState(RelayThreadStatus value,DWORD error)noexcept{
        std::lock_guard lock(publicationMutex_);
        error_=error;
        if(value==RelayThreadStatus::Running&&(revoked_||!Admission().Open()))value=RelayThreadStatus::Stopping;
        status_=value;actionPermit_->store(value==RelayThreadStatus::Running&&!revoked_);
        if(!revoked_&&(!notify_||!PostMessageW(notify_,StateMessage,0,0))){
            stopFault_=true;RevokeLocked();
        }
    }
    void CloseEvent(HANDLE& handle)noexcept{if(handle){if(!CloseHandle(handle))stopFault_=true;handle=nullptr;}}
public:
    static constexpr UINT ActionMessage=WM_APP+72;
    static constexpr UINT StateMessage=WM_APP+73;
    RelayThread()=default;
    RelayThread(const RelayThread&)=delete;
    RelayThread& operator=(const RelayThread&)=delete;
    ~RelayThread(){Stop();}
    RelayThreadStatus Status() const noexcept {return status_.load();}
    bool PhysicalReady()const noexcept{return physicalReady_.load();}
    DWORD Error() const noexcept {return error_.load();}
    std::shared_ptr<const std::atomic_bool> ActionPermit() const noexcept {return actionPermit_;}
    size_t PendingContacts() const noexcept {return pendingContacts_.load();}
    bool ContactsReleased()const noexcept{return contactsReleased_.load();}
    void PublishForeground(std::shared_ptr<const ForegroundSnapshot> snapshot){
        if(Admission().Open()&&foregroundEvent_&&snapshot){
            foregroundMailbox_.Publish(std::move(snapshot));if(!SetEvent(foregroundEvent_)){stopFault_=true;RequestStop();}
        }
    }
    void RequestIndicator() noexcept {if(Status()==RelayThreadStatus::Running){showIndicator_=true;if(controlEvent_&&!SetEvent(controlEvent_)){stopFault_=true;RequestStop();}}}
    void SuppressIndicator(bool value) noexcept {if(Admission().Open()&&suppressIndicator_.exchange(value)!=value&&controlEvent_&&!SetEvent(controlEvent_)){stopFault_=true;RequestStop();}}
    void RequestTaskbarReveal() noexcept {
        if(Status()==RelayThreadStatus::Running){revealTaskbar_=true;if(controlEvent_&&!SetEvent(controlEvent_)){stopFault_=true;RequestStop();}}
    }
    std::optional<QueuedMultiAction> Pop() {
        if(Status()!=RelayThreadStatus::Running || !Admission().Open()) {mailbox_.Clear();return {};}
        return mailbox_.Pop();
    }
    bool Start(HINSTANCE instance,HWND notify,MultiOptions options,bool requested,ReleasePermit permit,EdgeBindings edges={},bool wide=false,std::filesystem::path journal={},
        std::vector<MultiProfile> profiles={},std::shared_ptr<const std::atomic_bool> profileAvailability={},IndicatorBindings indicators={},bool showIndicator=false,std::shared_ptr<OutsideWatch> outside={},std::vector<PhysicalBinding> physicalBindings={},bool foregroundEvents=false,SupervisorAdmission supervisor={}) {
        if(!supervisor.Open())return false;
        if(stopRequested_||Status()!=RelayThreadStatus::Idle || !notify ||
            !RelayStartAllowed(requested&&options.enabled,HasRelayAccess(),true,permit.Fresh(GetTickCount64()),true)) return false;
        supervisor_=supervisor;
        stop_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!stop_) {error_=GetLastError();status_=RelayThreadStatus::Failed;return false;}
        controlEvent_=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(!controlEvent_){error_=GetLastError();CloseEvent(stop_);status_=RelayThreadStatus::Failed;return false;}
        if(foregroundEvents){
            foregroundEvent_=CreateEventW(nullptr,FALSE,FALSE,nullptr);
            if(!foregroundEvent_){error_=GetLastError();CloseEvent(controlEvent_);CloseEvent(stop_);status_=RelayThreadStatus::Failed;return false;}
        }
        notify_=notify;
        status_=RelayThreadStatus::Starting;
        try {
            worker_=std::thread([this,instance,options=std::move(options),permit,edges=std::move(edges),wide,journal=std::move(journal),profiles=std::move(profiles),profileAvailability=std::move(profileAvailability),indicators=std::move(indicators),showIndicator,outside=std::move(outside),physicalBindings=std::move(physicalBindings),foregroundEvents]() mutable {
                auto state=[&](RelayThreadStatus value,DWORD error=0) {
                    PublishState(value,error);
                };
                try {
                    auto relay=std::make_unique<RelayHost>();
                    relay->SetForegroundEventDriven(foregroundEvents);
                    if(!Admission().Open()) {state(RelayThreadStatus::Stopped);return;}
                    if(!relay->Start(instance,std::move(options),true,permit,
                        [&](const MultiAction& action,MultiMatch match) {
                            if(!PublishAction([&]{return mailbox_.Push(action,match);}))
                                throw std::runtime_error("Relay action delivery failed");
                        },std::move(edges),wide,[&](GesturePacket packet) {
                            if(!PublishAction([&]{return mailbox_.PushEdge(packet);}))
                                throw std::runtime_error("Relay edge delivery failed");
                        },std::move(journal),std::move(profiles),std::move(profileAvailability),std::move(indicators),showIndicator,std::move(outside),Admission())) {
                        state(RelayThreadStatus::Failed,relay->Error()?relay->Error():ERROR_ACCESS_DENIED);return;
                    }
                    PhysicalObserver physical;
                    if(relay->Registered()&&Admission().Open())physicalReady_=physical.Start(instance,physicalBindings,actionPermit_,[&](size_t i){
                        PublishAction([&]{return mailbox_.PushPhysical(i);});
                    },Admission());
                    state(relay->Registered()&&Admission().Open()?RelayThreadStatus::Running:RelayThreadStatus::Stopping);
                    bool failed=false;DWORD cause=0;
                    while(relay->Registered()&&Admission().Open()) {
                        HANDLE events[6]{stop_,controlEvent_,relay->HeartbeatHandle()};
                        DWORD count=3;
                        const DWORD foregroundIndex=count;
                        if(foregroundEvent_)events[count++]=foregroundEvent_;
                        const DWORD supervisorIndex=count;
                        if(supervisor_.owner&&supervisor_.stop){events[count++]=supervisor_.owner;events[count++]=supervisor_.stop;}
                        const DWORD wait=MsgWaitForMultipleObjectsEx(count,events,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
                        if(wait==WAIT_OBJECT_0) break;
                        if(supervisorIndex<count&&(wait==WAIT_OBJECT_0+supervisorIndex||wait==WAIT_OBJECT_0+supervisorIndex+1)){RequestStop();break;}
                        if(wait==WAIT_OBJECT_0+2)relay->HeartbeatReady();
                        else if(foregroundEvent_&&wait==WAIT_OBJECT_0+foregroundIndex){
                            if(auto snapshot=foregroundMailbox_.Take())relay->ApplyForeground(std::move(snapshot));
                        }else if(wait!=WAIT_OBJECT_0+1&&wait!=WAIT_OBJECT_0+count){failed=true;cause=GetLastError();break;}
                        MSG msg{};
                        // Bound processing so a busy input queue cannot starve shutdown.
                        for(int i=0;i<64 && PeekMessageW(&msg,nullptr,0,0,PM_REMOVE);++i) {
                            if(msg.message==WM_QUIT) {RequestStop();break;}
                            if(!Admission().Open()) break;
                            TranslateMessage(&msg);DispatchMessageW(&msg);
                            if(!relay->Registered()) break;
                            // Keep the heartbeat queued in normal FIFO order,
                            // even under a sustained stream of input messages.
                            relay->PollHeartbeat();
                            if(!relay->Registered())break;
                        }
                        if(relay->Registered() && Admission().Open()) {
                            relay->SuppressIndicator(suppressIndicator_.load());
                            if(showIndicator_.exchange(false)) relay->ShowIndicator();
                            if(revealTaskbar_.exchange(false)) relay->RevealTaskbar();
                        }
                    }
                    // Discard queued actions before teardown, including lock/fault cases.
                    actionPermit_->store(false);if(!physical.StopConfirmed()){failed=true;cause=ERROR_GEN_FAILURE;}physicalReady_=false;status_=RelayThreadStatus::Stopping;
                    mailbox_.Seal();revealTaskbar_=false;
                    failed=failed||relay->Faulted();
                    if(!cause) cause=relay->Error();
                    if(!relay->Stop()) {failed=true;if(!cause) cause=relay->Error();}
                    contactsReleased_=relay->KnownContactsReleased();pendingContacts_=relay->PendingContacts();
                    relay.reset();
                    state(failed?RelayThreadStatus::Failed:RelayThreadStatus::Stopped,failed?(cause?cause:ERROR_GEN_FAILURE):0);
                } catch(...) {
                    mailbox_.Seal();state(RelayThreadStatus::Failed,ERROR_UNHANDLED_EXCEPTION);
                }
            });
        } catch(...) {
            if(controlEvent_){CloseEvent(controlEvent_);}if(foregroundEvent_){CloseEvent(foregroundEvent_);}CloseEvent(stop_);status_=RelayThreadStatus::Failed;error_=ERROR_NOT_ENOUGH_MEMORY;return false;
        }
        return true;
    }
    void RequestStop() noexcept {
        std::lock_guard lock(publicationMutex_);
        RevokeLocked();
        if(Status()==RelayThreadStatus::Running||Status()==RelayThreadStatus::Starting)status_=RelayThreadStatus::Stopping;
    }
    bool StopWithin(DWORD budget)noexcept{
        RequestStop();
        if(!JoinWithin(worker_,budget)){stopFault_=true;return false;}
        ReleaseJoined();return true;
    }
    void Stop() noexcept {
        RequestStop();
        if(worker_.joinable()) worker_.join();
        ReleaseJoined();
    }
private:
    void ReleaseJoined()noexcept{
        if(stop_) {CloseEvent(stop_);}
        if(controlEvent_){CloseEvent(controlEvent_);}
        if(foregroundEvent_){CloseEvent(foregroundEvent_);}foregroundMailbox_.Take();
        mailbox_.Seal();
        revealTaskbar_=false;showIndicator_=false;suppressIndicator_=false;physicalReady_=false;
    }
public:
    bool StopConfirmed()const noexcept{
        return !stopFault_&&!worker_.joinable()&&!stop_&&!controlEvent_&&!foregroundEvent_&&!actionPermit_->load()&&
            !physicalReady_&&stopRequested_&&revoked_&&!notify_&&mailbox_.SealedAndEmpty()&&Status()==RelayThreadStatus::Stopped&&ContactsReleased()&&PendingContacts()==0;
    }
};
}
