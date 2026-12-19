#pragma once
#include "gamepad_edit_session.h"
#include "tablet_selection_commit.h"
#include "../input/tablet_device_scan.h"
#include "../input/tablet_verifier.h"
#include "../ipc/ui_runtime.h"
#include <sddl.h>
namespace touchtoys::app {
// A read-only scan result belongs to one exact packaged Settings host.
// Only the existing TabletJobThread performs hardware enumeration.
inline std::optional<std::string> EncodeSettingsTabletScan(const input::TabletScanResult& result){
    using namespace winrt::Windows::Data::Json;
    try{
        if(result.incomplete||result.readers.size()>16)return {};
        JsonArray readers;
        for(const auto& r:result.readers){
            if(r.path.empty()||r.path.size()>32767||r.name.empty()||r.name.size()>4096||r.volumes.size()>16)return {};
            JsonObject item;item.SetNamedValue(L"Path",JsonValue::CreateStringValue(r.path));
            item.SetNamedValue(L"Name",JsonValue::CreateStringValue(r.name));
            JsonArray volumes;
            for(const auto& v:r.volumes){
                if(v.instance.empty()||v.instance.size()>32767)return {};
                volumes.Append(JsonValue::CreateStringValue(v.instance));
            }
            item.SetNamedValue(L"Volumes",volumes);readers.Append(item);
        }
        auto bytes=winrt::to_string(readers.Stringify());
        if(bytes.size()>262144)return {};
        return bytes;
    }catch(...){return {};}
}
class SettingsTabletScan {
    winrt::handle process_,signal_;
    PTP_WAIT exitWait_{};
    HWINEVENTHOOK windowWatch_{};
    HWND window_{},notify_{};
    DWORD pid_{};
    GUID token_{},revision_{};
    uint64_t epoch_{};
    bool fault_{},revoked_{},verification_{};
    uint8_t state_{};
    std::string result_;input::TabletScanResult candidates_;
    inline static SettingsTabletScan* watched_{};
    static void CALLBACK Exited(PTP_CALLBACK_INSTANCE,void* owner,PTP_WAIT,TP_WAIT_RESULT)noexcept{
        PostMessageW(static_cast<HWND>(owner),ExitMessage,0,0);
    }
    static void CALLBACK Changed(HWINEVENTHOOK hook,DWORD event,HWND h,LONG object,LONG child,DWORD,DWORD)noexcept{
        auto* s=watched_;
        if(s&&s->windowWatch_==hook&&h==s->window_&&object==OBJID_WINDOW&&child==CHILDID_SELF&&
           (event==EVENT_OBJECT_HIDE||event==EVENT_OBJECT_DESTROY)){
            s->revoked_=true;PostMessageW(s->notify_,ExitMessage,0,0);
        }
    }
    bool CreateSignal(){
        HANDLE raw{};if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&raw))return false;
        winrt::handle userToken{raw};DWORD size{};GetTokenInformation(raw,TokenUser,nullptr,0,&size);
        std::vector<BYTE> user(size);if(!size||!GetTokenInformation(raw,TokenUser,user.data(),size,&size))return false;
        PWSTR sidText{};if(!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid,&sidText))return false;
        std::unique_ptr<void,decltype(&LocalFree)> sid(sidText,LocalFree);
        auto acl=std::wstring(L"D:P(A;;GA;;;")+sidText+L")";PSECURITY_DESCRIPTOR descriptor{};
        if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(),SDDL_REVISION_1,&descriptor,nullptr))return false;
        std::unique_ptr<void,decltype(&LocalFree)> sd(descriptor,LocalFree);
        SECURITY_ATTRIBUTES sa{sizeof(sa),descriptor,FALSE};
        wchar_t id[40]{};StringFromGUID2(token_,id,40);
        auto name=std::wstring(L"Local\\TouchToys.Settings.TabletScan.")+id;
        signal_.attach(CreateEventW(&sa,FALSE,FALSE,name.c_str()));
        return signal_&&GetLastError()!=ERROR_ALREADY_EXISTS;
    }
public:
    static constexpr UINT ExitMessage=WM_APP+127;
    ~SettingsTabletScan(){Stop();}
    bool Active()const noexcept{return bool(process_);}
    bool Confirmed()const noexcept{return !fault_&&!process_&&!signal_&&!exitWait_&&!windowWatch_;}
    bool Live()const noexcept{
        DWORD pid{};return Active()&&!fault_&&!revoked_&&window_&&IsWindowVisible(window_)&&
            GetWindowThreadProcessId(window_,&pid)&&pid==pid_&&WaitForSingleObject(process_.get(),0)==WAIT_TIMEOUT;
    }
    bool Current(uint64_t epoch)const noexcept{return Live()&&epoch==epoch_;}
    bool Verification()const noexcept{return Active()&&verification_;}
    bool Foreground()const noexcept{return Live()&&GetForegroundWindow()==window_;}
    bool Matches(DWORD pid,const GUID& token)const noexcept{
        return Live()&&pid==pid_&&InlineIsEqualGUID(token,token_);
    }
    bool Stop()noexcept{
        revoked_=true;
        if(watched_==this)watched_=nullptr;
        if(windowWatch_&&!UnhookWinEvent(windowWatch_))fault_=true;
        windowWatch_=nullptr;
        if(exitWait_){SetThreadpoolWait(exitWait_,nullptr,nullptr);WaitForThreadpoolWaitCallbacks(exitWait_,TRUE);CloseThreadpoolWait(exitWait_);exitWait_=nullptr;}
        if(signal_)SetEvent(signal_.get());
        signal_.close();process_.close();window_=notify_=nullptr;pid_=0;token_=revision_={};epoch_=0;state_=0;verification_=false;result_.clear();candidates_={};
        return Confirmed();
    }
    std::optional<ipc::UiRuntimeReply> Begin(HWND owner,DWORD pid,const GUID& revision,uint64_t epoch,bool verification=false){
        if(!Confirmed()||watched_||!owner||!pid||pid==GetCurrentProcessId()||!epoch||InlineIsEqualGUID(revision,GUID{}))return {};
        try{
            process_.attach(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
            if(!process_||GetProcessId(process_.get())!=pid||!VerifiedHybridBackdropProcess(process_.get())){Stop();return {};}
            pid_=pid;window_=ExactSettingsWindow(pid);notify_=owner;revoked_=false;revision_=revision;epoch_=epoch;
            if(!Live()||GetForegroundWindow()!=window_||FAILED(CoCreateGuid(&token_))||InlineIsEqualGUID(token_,GUID{})||!CreateSignal()){Stop();return {};}
            exitWait_=CreateThreadpoolWait(Exited,owner,nullptr);
            if(!exitWait_){Stop();return {};}
            SetThreadpoolWait(exitWait_,process_.get(),nullptr);
            watched_=this;windowWatch_=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_HIDE,nullptr,Changed,pid,GetWindowThreadProcessId(window_,nullptr),WINEVENT_OUTOFCONTEXT);
            if(!windowWatch_||!Live()){Stop();return {};}
            state_=1;verification_=verification;ipc::UiRuntimeReply reply(1);reply.token=token_;return reply;
        }catch(...){Stop();return {};}
    }
    bool Complete(const input::TabletScanResult& result,bool clean,uint64_t epoch){
        if(verification_||!Current(epoch)||state_!=1)return false;
        auto bytes=clean?EncodeSettingsTabletScan(result):std::nullopt;
        try{if(bytes)candidates_=result;else candidates_={};}
        catch(...){bytes.reset();candidates_={};}
        state_=bytes?2:3;result_=bytes?std::move(*bytes):std::string{};
        if(!SetEvent(signal_.get())){fault_=true;return false;}
        return true;
    }
    std::optional<ipc::UiRuntimeReply> Read(DWORD pid,const GUID& token,uint64_t epoch)const{
        if(verification_||!Matches(pid,token)||!Current(epoch)||!state_)return {};
        ipc::UiRuntimeReply reply(state_);reply.title=result_;return reply;
    }
    std::shared_ptr<const TabletSelectionCommit> TakeSelection(DWORD pid,const GUID& token,uint64_t epoch,uint32_t reader,uint32_t volume){
        if(verification_||!Matches(pid,token)||!Current(epoch)||state_!=2||GetForegroundWindow()!=window_)return {};
        try{
            auto pair=SelectTabletCandidate(candidates_,reader,volume);
            if(!pair)return {};
            HANDLE retained{};
            if(!DuplicateHandle(GetCurrentProcess(),process_.get(),GetCurrentProcess(),&retained,0,FALSE,DUPLICATE_SAME_ACCESS))return {};
            winrt::handle owner{retained};
            auto commit=std::make_shared<TabletSelectionCommit>();
            commit->revision=revision_;commit->epoch=epoch_;commit->pair=std::move(*pair);
            commit->process=std::move(owner);commit->window=window_;commit->pid=pid_;
            if(!commit->Live()||!Stop())return {};
            return commit;
        }catch(...){return {};}
    }
    bool PublishVerification(const input::TabletVerifyProgress& p,uint8_t cleanup,uint64_t epoch){
        if(!Verification()||!Current(epoch))return false;
        ipc::UiRuntimeReply reply(1);reply.title.resize(12);
        reply.title[0]=char(p.state);reply.title[1]=char(p.failure);reply.title[2]=char(p.step);
        reply.title[3]=char(p.mask);reply.title[4]=char(p.warmupSeen);reply.title[5]=char(p.coverage);
        reply.title[6]=char(p.lastGesture);reply.title[7]=char(cleanup);
        uint32_t reports=p.reports;std::memcpy(reply.title.data()+8,&reports,4);
        if(!ipc::ValidTabletVerificationReply(ipc::UiRuntimeOp::ReadTabletVerification,reply))return false;
        if(reply.title==result_)return true;
        result_=std::move(reply.title);
        if(!SetEvent(signal_.get())){fault_=true;return false;}
        return true;
    }
    std::optional<ipc::UiRuntimeReply> ReadVerification(DWORD pid,const GUID& token,uint64_t epoch)const{
        if(!Verification()||!Matches(pid,token)||!Current(epoch)||result_.size()!=12)return {};
        ipc::UiRuntimeReply reply(1);reply.title=result_;return reply;
    }
    bool CanEnd(DWORD pid,const GUID& token)const noexcept{
        return !Active()||(pid==pid_&&WaitForSingleObject(process_.get(),0)==WAIT_TIMEOUT&&
            (InlineIsEqualGUID(token,token_)||InlineIsEqualGUID(token,GUID{})));
    }
};
}