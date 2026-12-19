#pragma once
#include "custom_action.h"
#include "held_input.h"
#include "desktop_gate.h"
#include "input_language.h"
#include "scan_input.h"
#include "join_within.h"
#include "relay_admission.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <chrono>
#include <map>
namespace touchtoys::input {
enum class ActionOp { Execute, Acquire, Release, Move, Scroll, EnsureEnglish };
struct ActionRequest {
    ActionOp op{};
    CustomAction action;
    uint64_t owner{};
    std::vector<WORD> keys;
    bool appSpecific{};
    HWND target{};DWORD targetPid{};
    std::shared_ptr<const std::atomic_bool> source;
    LONG dx{},dy{};
};
inline bool ActionTargetMatches(HWND target,DWORD pid) noexcept {
    if(!target) return true;
    DWORD currentPid{};return GetForegroundWindow()==target && GetWindowThreadProcessId(target,&currentPid) && currentPid==pid;
}
class ActionQueue {
    std::deque<ActionRequest> queue_;
public:
    bool Push(ActionRequest request) {
        if(!queue_.empty() && (request.op==ActionOp::Move || request.op==ActionOp::Scroll)) {
            auto& last=queue_.back();
            if(last.op==request.op && last.source==request.source && last.target==request.target && last.targetPid==request.targetPid && last.appSpecific==request.appSpecific) {
                auto sum=[](LONG a,LONG b){return LONG(std::clamp(int64_t(a)+b,int64_t(-32767),int64_t(32767)));};
                last.dx=sum(last.dx,request.dx);last.dy=sum(last.dy,request.dy);return true;
            }
        }
        if(queue_.size()>=64) return false;
        queue_.push_back(std::move(request));return true;
    }
    std::optional<ActionRequest> Pop() {
        if(queue_.empty()) return {};
        auto r=std::move(queue_.front());queue_.pop_front();return r;
    }
    void Clear() noexcept {queue_.clear();}
    bool Empty() const noexcept {return queue_.empty();}
};
inline bool ActionAllowed(bool live,bool safe,bool appSpecific,bool profilesAvailable) noexcept {
    return live && safe && (!appSpecific || profilesAvailable);
}
inline bool ActionSourceAllowed(const std::shared_ptr<const std::atomic_bool>& source) noexcept {return !source || source->load();}
inline std::vector<INPUT> RelativeMousePackets(bool scroll,LONG x,LONG y) {
    std::vector<INPUT> packets;
    if(!scroll) {if(x||y){INPUT i{};i.type=INPUT_MOUSE;i.mi.dx=x;i.mi.dy=y;i.mi.dwFlags=MOUSEEVENTF_MOVE;packets.push_back(i);}}
    else {for(auto [delta,flag]:{std::pair<LONG,DWORD>{x,MOUSEEVENTF_HWHEEL},{y,MOUSEEVENTF_WHEEL}}) if(delta) {INPUT i{};i.type=INPUT_MOUSE;i.mi.mouseData=DWORD(delta);i.mi.dwFlags=flag;packets.push_back(i);}}
    return packets;
}
inline constexpr unsigned ActionActiveCheckMs=20,ActionIdleCheckMs=250;
inline constexpr unsigned ActionWaitMs(bool owners,bool injected,bool shortcutInjected)noexcept{
    return owners||injected||shortcutInjected?ActionActiveCheckMs:ActionIdleCheckMs;
}
// Worker is opt-in, scoped to a live relay session; owns every injected key.
class ActionWorker {
    std::mutex mutex_;
    std::condition_variable wake_;
    ActionQueue queue_;
    std::thread worker_;
    std::atomic_bool cancelled_{false},stopping_{false},failed_{false},languageFault_{false},desktopFault_{false};
    std::shared_ptr<const std::atomic_bool> live_,profileAvailability_;
    SupervisorAdmission supervisor_;
    unsigned neutralDelay_=22;
    bool Live() const noexcept {return !cancelled_ && !stopping_ && live_ && live_->load()&&supervisor_.Open();}
    bool ProfilesAvailable() const noexcept {return profileAvailability_ && profileAvailability_->load();}
    bool Post(ActionRequest request) {
        std::lock_guard lock(mutex_);
        if(!Live() || !worker_.joinable()) return false;
        if(!queue_.Push(std::move(request))) {
            cancelled_=true;queue_.Clear();failed_=true;wake_.notify_one();return false;
        }
        wake_.notify_one();return true;
    }
    void Run() noexcept {
        DesktopGate desktop;
        HeldInput held(neutralDelay_),shortcut(neutralDelay_);
        ScanPacketCache scanCache;
        uint64_t restoreUntil=0;
        struct HeldPermit {bool appSpecific;HWND target;DWORD pid;std::shared_ptr<const std::atomic_bool> source;};
        std::map<uint64_t,HeldPermit> heldPermits;
        auto physical=[](WORD k){return (GetAsyncKeyState(k)&0x8000)!=0;};
        auto send=[&](WORD k,bool down){
            return desktop.CanInteract()&&(!down||Live())&&scanCache.Send(k,down,ForegroundScan,[](INPUT p){
                return SendInput(1,&p,sizeof(p))==1;
            });
        };
        auto cleanup=[&] {
            const auto now=GetTickCount64();
            heldPermits.clear();
            const bool a=shortcut.ReleaseAll(now,send),b=held.ReleaseAll(now,send);
            if(!a || !b) failed_=true;
        };
        auto pruneHeld=[&] {
            for(auto it=heldPermits.begin();it!=heldPermits.end();) {
                const auto& permit=it->second;
                if(!ActionSourceAllowed(permit.source) || (permit.appSpecific && !ProfilesAvailable()) || !ActionTargetMatches(permit.target,permit.pid)) {
                    if(!held.Release(it->first,GetTickCount64(),send)) {failed_=cancelled_=true;return false;}
                    it=heldPermits.erase(it);
                } else ++it;
            }
            return true;
        };
        try {
            bool observedCancel=false;
            while(!stopping_) {
                std::optional<ActionRequest> request;
                {
                    std::unique_lock lock(mutex_);
                    // A held logical owner can be borrowed, suspended or a wheel
                    // pulse without an injected key. Keep the fast safety check
                    // for all of these, and for incomplete key-up cleanup.
                    const auto wait=ActionWaitMs(held.HasOwners(),held.HasInjected(),shortcut.HasInjected());
                    wake_.wait_for(lock,std::chrono::milliseconds(wait),[&]{
                        return stopping_||!queue_.Empty()||(cancelled_&&!observedCancel);
                    });
                    observedCancel=cancelled_;
                    if(stopping_) break;
                    if(!Live()) queue_.Clear();else request=queue_.Pop();
                }
                if(!Live() || !desktop.CanInteract()) {
                    cancelled_=true;cleanup();
                    // Cancellation is irreversible for this single-use worker.
                    // Exit only after every injected key is confirmed released;
                    // otherwise retain the original short retry cadence.
                    if(!held.HasInjected()&&!shortcut.HasInjected())break;
                    continue;
                }
                if(!pruneHeld() || !Live()) {cleanup();continue;}
                if(!held.Tick(GetTickCount64(),send)) {failed_=cancelled_=true;cleanup();continue;}
                if(!request) continue;
                const auto& r=*request;
                auto allowed=[&]{return ActionAllowed(Live(),desktop.CanInteract(),r.appSpecific,ProfilesAvailable()) && ActionTargetMatches(r.target,r.targetPid) && ActionSourceAllowed(r.source);};
                if(r.op==ActionOp::Release) {
                    heldPermits.erase(r.owner);
                    if(!held.Release(r.owner,GetTickCount64(),send)) {failed_=cancelled_=true;cleanup();}
                    continue;
                }
                if(!allowed()) continue;
                if(r.op==ActionOp::Move || r.op==ActionOp::Scroll) {
                    const auto packets=RelativeMousePackets(r.op==ActionOp::Scroll,r.dx,r.dy);
                    if(!packets.empty() && allowed() && SendInput(UINT(packets.size()),const_cast<INPUT*>(packets.data()),sizeof(INPUT))!=packets.size()) {failed_=cancelled_=true;cleanup();}
                    continue;
                }
                if(r.op==ActionOp::EnsureEnglish) {
                    if(GetTickCount64()>=restoreUntil&&allowed()&&!EnsureForegroundEnglish(r.target,r.targetPid,allowed))languageFault_=true;
                    continue;
                }
                if(r.op==ActionOp::Acquire) {
                    // Keep short press/release pairs in FIFO order rather than
                    // dropping a second press before the neutral timer expires.
                    if(IsLockShortcut(r.keys)){cleanup();if(allowed()&&!LockWorkStation())failed_=true;continue;}
                    const auto wait=held.WaitForKeys(r.keys,GetTickCount64());
                    if(wait)Sleep(wait);
                    if(!allowed())continue;
                    auto gatedSend=[&](WORD k,bool down){return (!down || allowed())&&send(k,down);};
                    if(!held.Acquire(r.owner,r.keys,GetTickCount64(),gatedSend,physical)) {
                        // Revoked target/source is cancellation only after clean rollback.
                        if(allowed()||held.HasUnownedInjected()){failed_=cancelled_=true;cleanup();}
                    }
                    else heldPermits[r.owner]={r.appSpecific,r.target,r.targetPid,r.source};
                    continue;
                }
                if(r.action.kind==CustomKind::TouchKeyboard) {
                    if(!ToggleTouchKeyboard(allowed) && allowed()) failed_=true;
                    continue;
                }
                if(r.action.kind==CustomKind::Launch) {
                    if(allowed() && !ExecuteCustom(r.action)) failed_=true;
                    continue;
                }
                if(r.action.kind!=CustomKind::Shortcut) continue;
                // Temporarily release only our injected keys, not borrowed physical keys.
                if(!held.Suspend(GetTickCount64(),send)) {failed_=cancelled_=true;cleanup();continue;}
                if(IsLockShortcut(r.action.keys)){
                    // Retire owned input before locking, without permanently cancelling the worker.
                    cleanup();
                    if(allowed()&&!LockWorkStation())failed_=true;
                    continue;
                }
                const bool brightnessOk=ExecuteBrightness(r.action.keys,allowed);
                if(!brightnessOk && allowed()) failed_=true;
                std::vector<WORD> keys;
                for(auto k:r.action.keys) if(SupportedInput(k)) keys.push_back(k);
                if(!keys.empty() && allowed()) {
                    if(neutralDelay_)Sleep(neutralDelay_);
                    const bool keyboard=std::any_of(keys.begin(),keys.end(),[](WORD k){return k<256;});
                    InputLanguageScope language(keyboard,allowed);
                    auto gatedSend=[&](WORD k,bool down){
                        if((down&&!allowed())||!send(k,down))return false;
                        language.Accepted(k,down);return true;
                    };
                    if(allowed() && shortcut.Acquire(1,keys,GetTickCount64(),gatedSend,physical)) {
                        for(int i=0;i<9 && allowed();++i) Sleep(5);
                        if(!shortcut.Release(1,GetTickCount64(),send)) {failed_=cancelled_=true;}
                    } else if(allowed()) {failed_=cancelled_=true;}
                    // A partially delivered shortcut is restored only after
                    // its actual accepted keys have retired. Restore may run
                    // during stop, but never on a different/secure desktop.
                    if(shortcut.HasInjected())cleanup();
                    if(!language.Restore([&]{return !shortcut.HasInjected()&&desktop.CanInteract();}))languageFault_=true;
                    if(language.Attempted())restoreUntil=GetTickCount64()+250;
                }
                if(Live() && desktop.CanInteract() && pruneHeld()) held.Resume(GetTickCount64(),physical);
                else {cancelled_=true;cleanup();}
            }
        } catch(...) {failed_=true;cancelled_=true;}
        // Retry only releases on the ordinary desktop; never inject into a secure desktop.
        for(int i=0;i<4;++i) {
            cleanup();
            if(!held.HasInjected()&&!shortcut.HasInjected()) break;
            Sleep(22);
        }
        if(held.HasInjected()||shortcut.HasInjected()) failed_=true;
        if(!desktop.ReleaseConfirmed())desktopFault_=true;
    }
public:
    ActionWorker()=default;
    ActionWorker(const ActionWorker&)=delete;
    ~ActionWorker(){Stop();}
    bool Start(std::shared_ptr<const std::atomic_bool> live,std::shared_ptr<const std::atomic_bool> profileAvailability,bool fastRepeat=true,SupervisorAdmission supervisor={}) {
        if(!supervisor.Open())return false;
        if(worker_.joinable() || stopping_ || cancelled_ || failed_ || !live || !live->load()) return false;
        supervisor_=supervisor;live_=std::move(live);profileAvailability_=std::move(profileAvailability);neutralDelay_=fastRepeat?22:0;
        try {worker_=std::thread([this]{Run();});return true;} catch(...) {failed_=true;return false;}
    }
    bool Execute(CustomAction action,bool appSpecific=false,HWND target=nullptr,DWORD pid=0,std::shared_ptr<const std::atomic_bool> source={}) {
        return action.Valid() && Post({ActionOp::Execute,std::move(action),0,{},appSpecific,target,pid,std::move(source)});
    }
    bool Acquire(uint64_t owner,std::vector<WORD> keys,bool appSpecific=false,HWND target=nullptr,DWORD pid=0,std::shared_ptr<const std::atomic_bool> source={}) {return Post({ActionOp::Acquire,{},owner,std::move(keys),appSpecific,target,pid,std::move(source)});}
    bool Relative(bool scroll,LONG dx,LONG dy,std::shared_ptr<const std::atomic_bool> source,bool appSpecific=false,HWND target=nullptr,DWORD pid=0) {
        if(!dx && !dy) return true;
        return Post({scroll?ActionOp::Scroll:ActionOp::Move,{},0,{},appSpecific,target,pid,std::move(source),dx,dy});
    }
    bool English(HWND target,DWORD pid,std::shared_ptr<const std::atomic_bool> source) {
        return target&&pid&&Post({ActionOp::EnsureEnglish,{},0,{},false,target,pid,std::move(source)});
    }
    bool Release(uint64_t owner) {return Post({ActionOp::Release,{},owner,{},false});}
    bool Failed() const noexcept {return failed_;}
    void Cancel() noexcept {
        {std::lock_guard lock(mutex_);cancelled_=true;queue_.Clear();}
        wake_.notify_one();
    }
    void RequestStop()noexcept{
        cancelled_=true;stopping_=true;
        {std::lock_guard lock(mutex_);queue_.Clear();}
        wake_.notify_one();
    }
    bool StopWithin(DWORD budget)noexcept{
        RequestStop();
        if(!JoinWithin(worker_,budget)){failed_=true;return false;}
        live_.reset();profileAvailability_.reset();return true;
    }
    void Stop()noexcept{
        // Destruction must not outlive a worker that captures this.
        RequestStop();if(worker_.joinable())worker_.join();
        live_.reset();profileAvailability_.reset();
    }
    bool StopConfirmed()noexcept{
        std::lock_guard lock(mutex_);
        return stopping_&&cancelled_&&!failed_&&!languageFault_&&!desktopFault_&&!worker_.joinable()&&queue_.Empty()&&!live_&&!profileAvailability_;
    }
};
}
