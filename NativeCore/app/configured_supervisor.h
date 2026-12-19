#pragma once
#include "configured_posture_policy.h"
#include "restricted_child.h"
#include "supervisor_pending_exit.h"
#include <algorithm>
namespace touchtoys::app {
// Owner-thread scheduler. Caller supplies only the already-authorized launch
// and ready verification functions. No hardware or executable trust shortcuts.
// No periodic timeout: deadlines exist only for startup settling, ready or stop.
struct SupervisorWaitCounts{
    uint64_t timeout{},messages{},process{},ready{},config{},parent{},failed{},exitRequest{},externalWake{};
};
class ConfiguredSupervisor {
    CoreConfigWatch& watch_;
    ConfiguredPosturePolicy policy_;
    RestrictedChild child_;
    SupervisorPendingExit* journal_{};
    ULONGLONG deadline_{};
    DWORD readyMs_,stopMs_,settleMs_;
    DevicePosture lastPosture_=DevicePosture::Unknown;
    ULONGLONG slateReadyAt_{};
    bool Settling(ULONGLONG now)const noexcept{return slateReadyAt_&&now<slateReadyAt_;}
    unsigned starts_{},exits_{};
    bool initialized_{},timedOut_{},watchFault_{},terminalOnDisable_{},modeExit_{},explicitExit_{},detachOnStart_{},detachedStart_{};
    SupervisorWaitCounts* waitCounts_{}; // optional diagnostic only
    void Fault()noexcept{
        policy_.Fault();deadline_=0;
        if(child_.Process())child_.RequestStop();
    }
    void RequestStop()noexcept{
        if(!child_.RequestStop()){Fault();return;}
        deadline_=GetTickCount64()+stopMs_;
    }
    void ReadConfig(bool notification=false)noexcept{
        const auto setting=notification?watch_.RefreshNotification():watch_.Refresh();policy_.Configuration(setting);
        if(terminalOnDisable_&&setting==CoreTabletSetting::Disabled){modeExit_=true;policy_.Close();}
        if(!watch_.Event()){watchFault_=true;policy_.Close();}
    }
    void ObserveExitRequest()noexcept{
        if(explicitExit_||!child_.ExitRequestEvent())return;
        const auto requested=WaitForSingleObject(child_.ExitRequestEvent(),0);
        if(requested==WAIT_OBJECT_0){explicitExit_=true;policy_.Close();}
        else if(requested!=WAIT_TIMEOUT)Fault();
    }
    void ReapIfExited()noexcept{
        if(!child_.Process())return;
        auto result=WaitForSingleObject(child_.Process(),0);
        if(result==WAIT_TIMEOUT)return;
        if(result!=WAIT_OBJECT_0){Fault();return;}
        // The request may arrive during the message pump or an already-running
        // stop. Once the child has exited, its event can no longer change.
        ObserveExitRequest();
        bool clean{};
        if(!child_.Reap(clean)){Fault();return;}
        ++exits_;
        // A late acknowledgement is not sufficient; the deadline is sticky.
        if(deadline_&&GetTickCount64()>=deadline_){timedOut_=true;policy_.Fault();}
        deadline_=0;
        if(policy_.Exited(clean)&&journal_&&!journal_->CompleteAcceptedExit())policy_.Fault();
    }
public:
    explicit ConfiguredSupervisor(CoreConfigWatch& watch,DWORD readyMs=5000,DWORD stopMs=5000,SupervisorPendingExit* journal=nullptr,DWORD settleMs=0,bool terminalOnDisable=false,bool detachOnStart=false)
        :watch_(watch),journal_(journal),readyMs_(readyMs),stopMs_(stopMs),settleMs_(settleMs),terminalOnDisable_(terminalOnDisable),detachOnStart_(detachOnStart){}
    void ObserveWaits(SupervisorWaitCounts* counts)noexcept{waitCounts_=counts;}
    bool Authorize(bool verified,bool safe)noexcept{return policy_.Authorize(verified,safe);}
    void Posture(DevicePosture p,bool notification=false)noexcept{
        if(p!=lastPosture_||notification){
            slateReadyAt_=p==DevicePosture::Slate&&settleMs_?GetTickCount64()+settleMs_:0;
            lastPosture_=p;
        }
        policy_.Posture(p);
    }
    void Session(bool safe)noexcept{policy_.Session(safe);}
    void Close()noexcept{policy_.Close();}
    FeaturePhase Phase()const noexcept{return policy_.Phase();}
    CoreTabletSetting Setting()const noexcept{return policy_.Setting();}
    bool ModeExitRequested()const noexcept{return modeExit_;}
    bool ExplicitExitRequested()const noexcept{return explicitExit_;}
    bool DetachedStartRequested()const noexcept{return detachedStart_;}
    bool CancelDetachedStart()noexcept{
        if(!detachOnStart_||!detachedStart_||child_.Process()||policy_.Phase()!=FeaturePhase::Starting)return false;
        if(!policy_.CancelStart())return false;
        detachedStart_=false;deadline_=0;return true;
    }
    bool HasChild()const noexcept{return child_.Process()!=nullptr;}
    unsigned Starts()const noexcept{return starts_;}
    unsigned Exits()const noexcept{return exits_;}
    bool TimedOut()const noexcept{return timedOut_;}
    bool WatchFault()const noexcept{return watchFault_;}
    // Pump must drain pending system messages and apply session/posture
    // changes. Return false if additional queued messages defer new launch.
    template<class Pump,class Launch,class Verify>
    bool Step(DWORD maxWait,Pump&& pump,Launch&& launch,Verify&& verify,HANDLE externalWake=nullptr){
        if(!initialized_){initialized_=true;ReadConfig();maxWait=0;}
        HANDLE handles[6]{};DWORD count=0;
        uint64_t SupervisorWaitCounts::* reasons[6]{};
        auto add=[&](HANDLE h,uint64_t SupervisorWaitCounts::* reason){handles[count]=h;reasons[count++]=reason;};
        if(child_.Process())add(child_.Process(),&SupervisorWaitCounts::process);
        if(policy_.Phase()==FeaturePhase::Starting&&child_.ReadyEvent())add(child_.ReadyEvent(),&SupervisorWaitCounts::ready);
        if(watch_.Event())add(watch_.Event(),&SupervisorWaitCounts::config);
        if(watch_.ParentEvent())add(watch_.ParentEvent(),&SupervisorWaitCounts::parent);
        if(!explicitExit_&&child_.ExitRequestEvent())add(child_.ExitRequestEvent(),&SupervisorWaitCounts::exitRequest);
        if(externalWake)add(externalWake,&SupervisorWaitCounts::externalWake);
        DWORD timeout=maxWait;
        if(deadline_){
            auto now=GetTickCount64();
            timeout=std::min(timeout,now>=deadline_?0u:static_cast<DWORD>(deadline_-now));
        }
        // Use the existing message wait for the single settling deadline.
        // No timer handle/thread and no timeout while not a launch candidate.
        if(slateReadyAt_&&policy_.LaunchCandidate()){
            const auto now=GetTickCount64();
            timeout=std::min(timeout,now>=slateReadyAt_?0u:static_cast<DWORD>(slateReadyAt_-now));
        }
        auto result=MsgWaitForMultipleObjectsEx(count,handles,timeout,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(waitCounts_){
            if(result==WAIT_TIMEOUT)++waitCounts_->timeout;
            else if(result==WAIT_FAILED||result-WAIT_OBJECT_0>count)++waitCounts_->failed;
            else if(result-WAIT_OBJECT_0==count)++waitCounts_->messages;
            else ++(waitCounts_->*reasons[result-WAIT_OBJECT_0]);
        }
        if(result==WAIT_FAILED||(result!=WAIT_TIMEOUT&&result-WAIT_OBJECT_0>count)){Fault();return false;}
        // Generation-scoped request is intent only, never a clean exit.
        ObserveExitRequest();
        // Process exit wins over a simultaneous configuration or ready event.
        ReapIfExited();
        if(deadline_&&GetTickCount64()>=deadline_){timedOut_=true;Fault();}
        const bool messagesDrained=pump();
        if(watch_.Event()&&watch_.Changed())ReadConfig(true);
        ObserveExitRequest();
        // Recheck after the pump: don't reinterpret an unsolicited exit as
        // a cooperative stop merely because a config change arrived.
        ReapIfExited();
        if(deadline_&&GetTickCount64()>=deadline_){timedOut_=true;Fault();}
        if(policy_.Phase()==FeaturePhase::Dormant){
            if(!messagesDrained)return true;
            // Close the notification/read race as far as a read-only watcher
            // can: always reread just before a potential launch decision.
            if(policy_.LaunchCandidate()&&Settling(GetTickCount64()))return true;
            if(watch_.Event()&&policy_.LaunchCandidate())ReadConfig();
            if(policy_.LaunchCandidate()&&Settling(GetTickCount64()))return true;
            if(HIWORD(GetQueueStatus(QS_ALLINPUT)))return true;
        }
        switch(policy_.Reconcile()){
        case FeatureCommand::Start:{
            if(detachOnStart_){detachedStart_=true;return true;}
            if(journal_&&!journal_->Begin()){Fault();break;}
            const auto generation=child_.CreatedCount();
            const bool launched=launch(child_);
            if(!launched||!child_.Process()||child_.CreatedCount()==generation||!child_.TransportHealthy()){
                // Only clear this attempt's marker when transport proves no
                // successful CreateProcess happened. Exceptions retain it.
                if(!launched&&!child_.Process()&&child_.CreatedCount()==generation&&child_.TransportHealthy()&&journal_)
                    (void)journal_->CancelUnstartedAttempt();
                Fault();break;
            }
            ++starts_;deadline_=GetTickCount64()+readyMs_;break;
        }
        case FeatureCommand::Stop:
            RequestStop();break;
        default:break;
        }
        const auto ready=policy_.Phase()==FeaturePhase::Starting?WaitForSingleObject(child_.ReadyEvent(),0):WAIT_TIMEOUT;
        if(ready!=WAIT_TIMEOUT&&ready!=WAIT_OBJECT_0){Fault();return false;}
        if(policy_.Phase()==FeaturePhase::Starting&&ready==WAIT_OBJECT_0){
            ReapIfExited();
            if(policy_.Phase()==FeaturePhase::Starting){
                if(GetTickCount64()>=deadline_){timedOut_=true;Fault();}
                else{
                    const bool verified=verify(child_);
                    // Verification can take time or deliver synchronous window
                    // messages. Drain revocations/config before accepting ready.
                    const bool drained=pump();
                    if(watch_.Event()&&watch_.Changed())ReadConfig(true);
                    ReapIfExited();
                    if(policy_.Phase()==FeaturePhase::Starting){
                        if(GetTickCount64()>=deadline_){timedOut_=true;Fault();}
                        else if(policy_.Reconcile()==FeatureCommand::Stop)RequestStop();
                        else if(!verified)Fault();
                        else if(drained&&!HIWORD(GetQueueStatus(QS_ALLINPUT))){
                            if(!child_.ReleaseBootstrapHandles())Fault();
                            else if(!policy_.Ready())Fault();else deadline_=0;
                        }
                    }
                }
            }
        }
        return true;
    }
};
}
