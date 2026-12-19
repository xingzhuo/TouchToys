#pragma once
#include "gamepad_edit_batch.h"
#include "ball_shared_admission.h"
#include <map>
namespace touchtoys::app {

// Owner-thread confined. A draft owns no settings writer and cannot emit
// input. The save worker receives a detached, immutable-by-convention batch.
class GamepadEditDraft {
    using Key=std::pair<std::wstring,uint32_t>;
    GUID revision_{};
    uint64_t epoch_{};
    uint32_t layout_{};
    bool active_{},fault_{};
    std::map<Key,std::string> nodes_;
public:
    bool Begin(const GUID& revision,uint64_t epoch,uint32_t layout)noexcept{
        if(active_||!epoch||layout>=128||InlineIsEqualGUID(revision,GUID{}))return false;
        revision_=revision;epoch_=epoch;layout_=layout;active_=true;fault_=false;return true;
    }
    bool Active()const noexcept{return active_;}
    bool Current(uint64_t epoch)const noexcept{return active_&&!fault_&&epoch==epoch_;}
    void Cancel()noexcept{nodes_.clear();active_=fault_=false;revision_={};epoch_=0;layout_=0;}
    bool Stage(std::string patch,uint64_t epoch)noexcept{
        if(!active_)return false;
        if(!Current(epoch)){fault_=true;return false;}
        try{
            if(patch.empty()||patch.size()>4096){fault_=true;return false;}
            auto edit=JsonObject::Parse(winrt::to_hstring(patch));
            double layout{},slot{};
            if(edit.Size()!=14||edit.GetNamedNumber(L"Version",0)!=2||
                edit.GetNamedString(L"Operation",L"")!=L"GamepadGeometry"||
                !edit.HasKey(L"Target")||!edit.GetNamedString(L"Target").empty()||
                !Number(edit,L"Layout",layout,0,127,true)||uint32_t(layout)!=layout_||
                !Number(edit,L"Index",slot,0,63,true)){fault_=true;return false;}
            auto kind=edit.GetNamedString(L"Kind");
            if((kind!=L"Control"&&kind!=L"Shield"&&kind!=L"Selector")||
                (kind==L"Shield"&&slot>=32)||(kind==L"Selector"&&slot!=0)){fault_=true;return false;}
            Key key{std::wstring(kind),uint32_t(slot)};
            if(!nodes_.contains(key)&&nodes_.size()>=97){fault_=true;return false;}
            nodes_.insert_or_assign(std::move(key),std::move(patch));return true;
        }catch(...){fault_=true;return false;}
    }
    // Only called after editing contacts/resources have been released.
    std::optional<GamepadEditCommit> Take(uint64_t epoch,bool released)noexcept{
        if(!Current(epoch)||!released)return {};
        try{
            GamepadEditCommit result{revision_,epoch_,{}};
            result.patches.reserve(nodes_.size());
            for(const auto& [key,patch]:nodes_)result.patches.push_back(patch);
            Cancel();return result;
        }catch(...){fault_=true;return {};}
    }
};
inline HWND ExactSettingsWindow(DWORD pid)noexcept{
    if(!pid)return nullptr;
    struct Lookup{DWORD pid;HWND window{};bool ambiguous{};} lookup{pid};
    if(!EnumWindows([](HWND h,LPARAM data)->BOOL{
        auto& l=*reinterpret_cast<Lookup*>(data);DWORD owner{};
        if(!GetWindowThreadProcessId(h,&owner)||owner!=l.pid)return TRUE;
        wchar_t title[128]{},cls[128]{};
        GetWindowTextW(h,title,128);
        if(std::wstring_view(title)!=L"TouchToys Native TEST - WinUI settings")return TRUE;
        if(l.window||!GetClassNameW(h,cls,128)||std::wstring_view(cls)!=L"WinUIDesktopWin32WindowClass"){
            l.ambiguous=true;return FALSE;
        }
        l.window=h;return TRUE;
    },reinterpret_cast<LPARAM>(&lookup))||lookup.ambiguous)return nullptr;
    return lookup.window;
}
// Retain the exact kernel process, not just the PID. A destroyed/replaced
// settings window or a dead peer invalidates the scope. No resident worker.
class GamepadEditSession {
    winrt::handle owner_;
    HWND window_{};
    DWORD pid_{};
    GUID token_{};
    GamepadEditDraft draft_;
    PTP_WAIT exitWait_{};
    HWINEVENTHOOK windowWatch_{};
    HWND notify_{};
    bool watchFault_{};
    inline static GamepadEditSession* watched_{};
    static void CALLBACK WindowChanged(HWINEVENTHOOK hook,DWORD event,HWND h,LONG object,LONG child,DWORD,DWORD)noexcept{
        auto* s=watched_;
        if(s&&s->windowWatch_==hook&&h==s->window_&&object==OBJID_WINDOW&&child==CHILDID_SELF&&
            (event==EVENT_OBJECT_DESTROY||event==EVENT_OBJECT_HIDE))
            PostMessageW(s->notify_,ExitMessage,0,0);
    }
    static void CALLBACK Exited(PTP_CALLBACK_INSTANCE,void* owner,PTP_WAIT,TP_WAIT_RESULT)noexcept{
        PostMessageW(static_cast<HWND>(owner),ExitMessage,0,0);
    }
public:
    static constexpr UINT ExitMessage=WM_APP+124;
    ~GamepadEditSession(){Cancel();}
    bool ArmExit(HWND owner)noexcept{
        if(!owner||!Live()||exitWait_||watched_||watchFault_)return false;
        exitWait_=CreateThreadpoolWait(Exited,owner,nullptr);
        if(!exitWait_)return false;
        SetThreadpoolWait(exitWait_,owner_.get(),nullptr);
        notify_=owner;
        const auto thread=GetWindowThreadProcessId(window_,nullptr);
        if(!thread){Cancel();return false;}
        windowWatch_=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_HIDE,nullptr,WindowChanged,pid_,thread,WINEVENT_OUTOFCONTEXT);
        if(!windowWatch_){Cancel();return false;}
        watched_=this;
        return Live();
    }
    bool Current(uint64_t epoch)const noexcept{return Live()&&draft_.Current(epoch);}
    bool MatchesOwner(DWORD pid)const noexcept{return pid&&pid==pid_&&Live();}
    bool Active()const noexcept{return draft_.Active();}
    bool Live()const noexcept{
        return Active()&&owner_&&GetProcessId(owner_.get())==pid_&&
            WaitForSingleObject(owner_.get(),0)==WAIT_TIMEOUT&&
            window_&&ExactSettingsWindow(pid_)==window_&&IsWindowVisible(window_);
    }
    bool Matches(DWORD pid,const GUID& token)const noexcept{
        return pid&&pid==pid_&&!InlineIsEqualGUID(token,GUID{})&&InlineIsEqualGUID(token,token_)&&Live();
    }
    std::optional<GUID> Begin(DWORD pid,const GUID& revision,uint64_t epoch,uint32_t layout)noexcept{
        if(Active()||watchFault_||!pid||pid==GetCurrentProcessId())return {};
        winrt::handle process{OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid)};
        if(!process||GetProcessId(process.get())!=pid||!VerifiedHybridBackdropProcess(process.get()))return {};
        auto window=ExactSettingsWindow(pid);GUID token{};
        if(!window||!IsWindowVisible(window)||GetForegroundWindow()!=window||
            FAILED(CoCreateGuid(&token))||InlineIsEqualGUID(token,GUID{})||
            WaitForSingleObject(process.get(),0)!=WAIT_TIMEOUT||!draft_.Begin(revision,epoch,layout))return {};
        owner_=std::move(process);window_=window;pid_=pid;token_=token;return token;
    }
    bool Stage(std::string patch,uint64_t epoch)noexcept{
        return Live()&&draft_.Stage(std::move(patch),epoch);
    }
    std::optional<GamepadEditCommit> Take(DWORD pid,const GUID& token,uint64_t epoch,bool released)noexcept{
        if(!Matches(pid,token))return {};
        auto batch=draft_.Take(epoch,released);
        if(batch&&!Cancel())return {};
        return batch;
    }
    bool Cancel()noexcept{
        if(watched_==this)watched_=nullptr;
        if(windowWatch_){if(!UnhookWinEvent(windowWatch_))watchFault_=true;windowWatch_=nullptr;}
        notify_=nullptr;
        if(exitWait_){SetThreadpoolWait(exitWait_,nullptr,nullptr);WaitForThreadpoolWaitCallbacks(exitWait_,TRUE);CloseThreadpoolWait(exitWait_);exitWait_=nullptr;}
        draft_.Cancel();owner_.close();window_=nullptr;pid_=0;token_={};
        return !watchFault_;
    }
};
}