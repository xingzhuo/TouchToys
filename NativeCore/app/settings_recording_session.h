#pragma once
#include "gamepad_edit_session.h"
#include "../input/physical_recording.h"
#include "../ipc/ui_runtime.h"
#include <sddl.h>
namespace touchtoys::app {
// One explicit foreground Settings recording. No input actions, no saved
// key history, no background recording. The owner thread owns the lifetime.
class SettingsRecordingSession {
    input::PhysicalRecordingSource source_;
    winrt::handle process_,event_;
    PTP_WAIT exitWait_{};
    HWINEVENTHOOK foregroundWatch_{},windowWatch_{};
    HWND window_{},notify_{};
    DWORD pid_{};
    GUID token_{};
    input::RecordingKind kind_{};
    bool fault_{};
    inline static SettingsRecordingSession* watched_{};
    static void CALLBACK Exited(PTP_CALLBACK_INSTANCE,void* owner,PTP_WAIT,TP_WAIT_RESULT)noexcept{
        PostMessageW(static_cast<HWND>(owner),ExitMessage,0,0);
    }
    static void CALLBACK Changed(HWINEVENTHOOK hook,DWORD event,HWND h,LONG object,LONG child,DWORD,DWORD)noexcept{
        auto* s=watched_;
        if(!s||!s->notify_)return;
        if((hook==s->foregroundWatch_&&event==EVENT_SYSTEM_FOREGROUND&&h!=s->window_)||
           (hook==s->windowWatch_&&h==s->window_&&object==OBJID_WINDOW&&child==CHILDID_SELF&&
            (event==EVENT_OBJECT_HIDE||event==EVENT_OBJECT_DESTROY))){
            // Latch revocation even if focus returns before the owner message.
            s->revoked_=true;PostMessageW(s->notify_,ExitMessage,0,0);
        }
    }
    bool revoked_{};
    static std::wstring EventName(const GUID& token){
        wchar_t id[40]{};StringFromGUID2(token,id,40);
        return std::wstring(L"Local\\TouchToys.Settings.Recording.")+id;
    }
    bool CreateSignal(){
        HANDLE raw{};if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&raw))return false;
        winrt::handle userToken{raw};DWORD size{};GetTokenInformation(raw,TokenUser,nullptr,0,&size);
        std::vector<BYTE> user(size);if(!size||!GetTokenInformation(raw,TokenUser,user.data(),size,&size))return false;
        PWSTR sidText{};if(!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid,&sidText))return false;
        std::unique_ptr<void,decltype(&LocalFree)> sid(sidText,LocalFree);
        auto acl=std::wstring(L"D:P(A;;GA;;;")+sidText+L")";
        PSECURITY_DESCRIPTOR descriptor{};
        if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(),SDDL_REVISION_1,&descriptor,nullptr))return false;
        std::unique_ptr<void,decltype(&LocalFree)> sd(descriptor,LocalFree);
        SECURITY_ATTRIBUTES sa{sizeof(sa),descriptor,FALSE};
        event_.attach(CreateEventW(&sa,FALSE,FALSE,EventName(token_).c_str()));
        return event_&&GetLastError()!=ERROR_ALREADY_EXISTS;
    }
public:
    static constexpr UINT ExitMessage=WM_APP+126;
    ~SettingsRecordingSession(){Stop();}
    bool Active()const noexcept{return bool(process_);}
    bool Confirmed()const noexcept{return !fault_&&!process_&&!event_&&!exitWait_&&!foregroundWatch_&&!windowWatch_&&!source_.Active();}
    // Cheap predicate for low-level hooks; no window enumeration or disk I/O.
    bool Live()const noexcept{
        DWORD pid{};
        return Active()&&!fault_&&!revoked_&&window_&&GetForegroundWindow()==window_&&IsWindowVisible(window_)&&
            GetWindowThreadProcessId(window_,&pid)&&pid==pid_&&WaitForSingleObject(process_.get(),0)==WAIT_TIMEOUT;
    }
    bool Matches(DWORD pid,const GUID& token)const noexcept{
        return Active()&&pid==pid_&&InlineIsEqualGUID(token,token_)&&WaitForSingleObject(process_.get(),0)==WAIT_TIMEOUT;
    }
    bool Stop()noexcept{
        revoked_=true;
        if(!source_.Stop())fault_=true;
        if(watched_==this)watched_=nullptr;
        if(foregroundWatch_&&!UnhookWinEvent(foregroundWatch_))fault_=true;
        if(windowWatch_&&!UnhookWinEvent(windowWatch_))fault_=true;
        foregroundWatch_=windowWatch_=nullptr;
        if(exitWait_){SetThreadpoolWait(exitWait_,nullptr,nullptr);WaitForThreadpoolWaitCallbacks(exitWait_,TRUE);CloseThreadpoolWait(exitWait_);exitWait_=nullptr;}
        if(event_)SetEvent(event_.get()); // wake a waiting managed reader on revocation
        event_.close();process_.close();window_=notify_=nullptr;pid_=0;token_={};kind_={};
        return Confirmed();
    }
    std::optional<ipc::UiRuntimeReply> Start(HWND owner,DWORD pid,input::RecordingKind kind){
        if(!Confirmed()||watched_||!owner||!pid||pid==GetCurrentProcessId()||
            (kind!=input::RecordingKind::Keyboard&&kind!=input::RecordingKind::Gamepad))return {};
        try{
            process_.attach(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
            if(!process_||GetProcessId(process_.get())!=pid||!VerifiedHybridBackdropProcess(process_.get())){Stop();return {};}
            pid_=pid;window_=ExactSettingsWindow(pid);notify_=owner;kind_=kind;revoked_=false;
            if(!Live()||FAILED(CoCreateGuid(&token_))||InlineIsEqualGUID(token_,GUID{})||!CreateSignal()){Stop();return {};}
            exitWait_=CreateThreadpoolWait(Exited,owner,nullptr);
            if(!exitWait_){Stop();return {};}
            SetThreadpoolWait(exitWait_,process_.get(),nullptr);
            watched_=this;
            foregroundWatch_=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,Changed,0,0,WINEVENT_OUTOFCONTEXT);
            windowWatch_=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_HIDE,nullptr,Changed,pid,GetWindowThreadProcessId(window_,nullptr),WINEVENT_OUTOFCONTEXT);
            if(!foregroundWatch_||!windowWatch_||!Live()||!source_.Start(owner,kind,[this]{return Live();})){Stop();return {};}
            ipc::UiRuntimeReply reply(1);reply.token=token_;return reply;
        }catch(...){Stop();return {};}
    }
    void OnGameInput(){if(Active())source_.OnGameInput();}
    bool OnWake()noexcept{
        if(!Active())return Confirmed();
        if(!Live()||!source_.Healthy())return Stop();
        if(!SetEvent(event_.get())){fault_=true;Stop();return false;}
        return true;
    }
    std::optional<ipc::UiRuntimeReply> Take(DWORD pid,const GUID& token){
        if(!Matches(pid,token))return {};
        if(!Live()){Stop();return {};}
        auto values=source_.Take();if(!values){Stop();return {};}
        ipc::UiRuntimeReply reply{uint8_t(kind_)};
        reply.title.resize(values->size()*4);
        if(!values->empty())std::memcpy(reply.title.data(),values->data(),reply.title.size());
        return reply;
    }
    bool End(DWORD pid,const GUID& token)noexcept{
        if(!Active())return Confirmed(); // already released, no information disclosed
        if(!Matches(pid,token)&&!(InlineIsEqualGUID(token,GUID{})&&pid==pid_&&WaitForSingleObject(process_.get(),0)==WAIT_TIMEOUT))return false;
        return Stop();
    }
};
}