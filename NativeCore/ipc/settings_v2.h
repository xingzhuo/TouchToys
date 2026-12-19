#pragma once
#include "../app/settings_write_store.h"
#include "../app/settings_change.h"
#include "../app/tablet_device_settings.h"
#include "../app/tablet_selection_commit.h"
#include "../app/launcher_edit.h"
#include "../app/native_settings.h"
#include "../app/settings_recovery.h"
#include "../app/gamepad_edit_batch.h"
#include <sddl.h>
#include <thread>
#include <mutex>
#include <functional>
#include <vector>
#include <array>
#include <condition_variable>
#include <deque>
#include "ui_runtime.h"
namespace touchtoys::ipc {
inline constexpr uint32_t SettingsMagic=0x32535454u,SettingsMax=8u*1024*1024;
enum class SettingsOp:uint32_t {Read=1,Write=2,Import=3};
enum class SettingsStatus:uint32_t {Ok=0,Stale=1,Invalid=2,IoError=3};
struct SettingsFrame {
    uint32_t magic=SettingsMagic,code{},length{};
    GUID revision{};
};
static_assert(sizeof(SettingsFrame)==28);
inline bool SameRevision(const GUID& a,const GUID& b)noexcept{return InlineIsEqualGUID(a,b)!=FALSE;}
inline bool ValidRequest(const SettingsFrame& frame)noexcept{
    if(frame.magic!=SettingsMagic||frame.length>SettingsMax)return false;
    if(frame.code==uint32_t(UiRuntimeOp::BallPointer)||frame.code==uint32_t(UiRuntimeOp::DialPointer))return frame.length==sizeof(BallPointerSample)&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::PadPointer))return input::ValidRawPresentationBatchSize(frame.length)&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::ArkPointer))return frame.length==sizeof(ArkPointerSample)&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::AcknowledgeGamepadRelease))return frame.length==14&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::RegisterGamepadWindows)||frame.code==uint32_t(UiRuntimeOp::ResumeGamepadShared))return frame.length==4&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::GamepadPointer))return ValidGamepadBatchSize(frame.length)&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::ObserveRoleSharedBackdrop))return frame.length==RoleSharedObservationQuerySize&&InlineIsEqualGUID(frame.revision,GUID{});
    if(IsPresentationAcquireOp(frame.code))return (frame.length==0||frame.length==SharedAcquireSize)&&InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::BeginGamepadEdit))return frame.length==4&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::CommitGamepadEdit))return frame.length==0&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::CancelGamepadEdit))return frame.length==0;
    if(frame.code==uint32_t(UiRuntimeOp::BeginPhysicalRecording))return frame.length==1&&InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::TakePhysicalRecording))return frame.length==0&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::EndPhysicalRecording))return frame.length==0;
    if(frame.code==uint32_t(UiRuntimeOp::BeginTabletScan)||frame.code==uint32_t(UiRuntimeOp::ReadTabletScan))return frame.length==0&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::EndTabletScan))return frame.length==0;
    if(frame.code==uint32_t(UiRuntimeOp::CommitTabletSelection))return frame.length==8&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::BeginTabletVerification)||frame.code==uint32_t(UiRuntimeOp::ReadTabletVerification))return frame.length==0&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(frame.code==uint32_t(UiRuntimeOp::EndTabletVerification))return frame.length==0;
    if(frame.code==uint32_t(UiRuntimeOp::SetTabletVolumeMode))return frame.length==1&&!InlineIsEqualGUID(frame.revision,GUID{});
    if(IsUiRuntimeOp(frame.code))return frame.length==0&&((IsOverlayWriteOp(frame.code)||MediaNeedsToken(frame.code)||CenterEventNeedsToken(frame.code)||frame.code==uint32_t(UiRuntimeOp::ReadBallVisual)||frame.code==uint32_t(UiRuntimeOp::ReadDialVisual)||frame.code==uint32_t(UiRuntimeOp::ReadPadVisual)||frame.code==uint32_t(UiRuntimeOp::ReadArkVisual)||frame.code==uint32_t(UiRuntimeOp::ReadGamepadVisual)||frame.code==uint32_t(UiRuntimeOp::QueryGamepadTransition)||frame.code==uint32_t(UiRuntimeOp::ReserveBallGlass)||frame.code==uint32_t(UiRuntimeOp::AcquireSharedBackdrop))!=bool(InlineIsEqualGUID(frame.revision,GUID{})));
    return (frame.code==uint32_t(SettingsOp::Read)&&frame.length==0)||
        ((frame.code==uint32_t(SettingsOp::Write)||frame.code==uint32_t(SettingsOp::Import))&&frame.length!=0);
}
inline SettingsStatus StatusOf(app::SettingsWriteStore::Result r)noexcept{
    switch(r){case app::SettingsWriteStore::Result::Applied:return SettingsStatus::Ok;
    case app::SettingsWriteStore::Result::Stale:return SettingsStatus::Stale;
    case app::SettingsWriteStore::Result::Invalid:return SettingsStatus::Invalid;
    default:return SettingsStatus::IoError;}
}
class SettingsTransactions {
    app::SettingsWriteStore store_;
    std::mutex lock_;
    std::string snapshot_;
    GUID revision_{};
    void Refresh(){
        auto raw=store_.Snapshot();
        if(raw!=snapshot_||SameRevision(revision_,GUID{})){
            GUID next{};winrt::check_hresult(CoCreateGuid(&next));
            snapshot_=std::move(raw);revision_=next;
        }
    }
public:
    explicit SettingsTransactions(const std::filesystem::path& path):store_(path){}
    std::pair<SettingsFrame,std::string> Handle(SettingsFrame request,std::string_view body,app::SettingsChange* change=nullptr)noexcept{
        SettingsFrame reply{};reply.code=uint32_t(SettingsStatus::Invalid);
        if(IsUiRuntimeOp(request.code)||!ValidRequest(request)||body.size()!=request.length)return {reply,{}};
        try{
            std::lock_guard guard(lock_);Refresh();reply.revision=revision_;
            if(request.code==uint32_t(SettingsOp::Read)){
                reply.code=uint32_t(SettingsStatus::Ok);reply.length=uint32_t(snapshot_.size());return {reply,snapshot_};
            }
            if(!SameRevision(request.revision,revision_)){reply.code=uint32_t(SettingsStatus::Stale);return {reply,{}};}
            const bool importing=request.code==uint32_t(SettingsOp::Import);
            auto classification=importing?app::SettingsChange::Input:app::ClassifySettingsChange(snapshot_,std::string(body));
            reply.code=uint32_t(StatusOf(store_.Commit(snapshot_,body,importing)));
            if(change&&reply.code==uint32_t(SettingsStatus::Ok))*change=classification;
            Refresh();reply.revision=revision_;return {reply,{}};
        }catch(...){reply.code=uint32_t(SettingsStatus::IoError);return {reply,{}};}
    }
    SettingsStatus EditNativeSettings(const GUID& revision,const app::NativeSettingsEdit& edit,app::SettingsChange& changed,bool allowSharedAppearance)noexcept{
        changed=app::SettingsChange::None;
        try{
            std::lock_guard guard(lock_);Refresh();
            if(!SameRevision(revision,revision_))return SettingsStatus::Stale;
            auto proposed=app::ApplyNativeSettings(snapshot_,edit);
            if(!proposed)return SettingsStatus::Invalid;
            auto classification=app::ClassifySettingsChange(snapshot_,*proposed);
            if(classification==app::SettingsChange::None)return SettingsStatus::Ok;
            if(classification!=app::SettingsChange::PanelOnly&&(!edit.InputSettings()||!allowSharedAppearance))return SettingsStatus::Invalid;
            auto result=StatusOf(store_.Commit(snapshot_,*proposed));
            if(result==SettingsStatus::Ok){changed=classification;Refresh();}
            return result;
        }catch(...){return SettingsStatus::IoError;}
    }
    SettingsStatus ReplaceNative(const GUID& revision,std::optional<std::string_view> importing,bool preserveLaunchers)noexcept{
        try{
            std::lock_guard guard(lock_);Refresh();
            if(!SameRevision(revision,revision_))return SettingsStatus::Stale;
            auto proposed=importing?app::ValidateNativeImport(*importing):app::NativeResetDocument(snapshot_,preserveLaunchers);
            if(!proposed)return SettingsStatus::Invalid;
            // Full replacements always back up the previous file, even if semantically identical.
            auto result=StatusOf(store_.Commit(snapshot_,*proposed,true));
            if(result==SettingsStatus::Ok)Refresh();
            return result;
        }catch(...){return SettingsStatus::IoError;}
    }
    SettingsStatus EditLauncher(const GUID& revision,const app::LauncherEdit& edit)noexcept{
        try{
            std::lock_guard guard(lock_);Refresh();
            if(!SameRevision(revision,revision_))return SettingsStatus::Stale;
            auto proposed=app::ApplyLauncherEdit(snapshot_,edit);
            if(!proposed||app::ClassifySettingsChange(snapshot_,*proposed)!=app::SettingsChange::PanelOnly)return SettingsStatus::Invalid;
            auto result=StatusOf(store_.Commit(snapshot_,*proposed));
            if(result==SettingsStatus::Ok)Refresh();
            return result;
        }catch(...){return SettingsStatus::IoError;}
    }
    SettingsStatus TabletMode(const GUID& revision,uint8_t mode,bool& changed)noexcept{
        changed=false;
        try{
            std::lock_guard guard(lock_);Refresh();
            if(!SameRevision(revision,revision_))return SettingsStatus::Stale;
            auto proposed=app::EditTabletVolumePreference(snapshot_,mode);
            if(!proposed)return SettingsStatus::Invalid;
            if(!proposed->changed)return SettingsStatus::Ok;
            auto result=StatusOf(store_.Commit(snapshot_,proposed->document));
            if(result==SettingsStatus::Ok){changed=true;Refresh();}
            return result;
        }catch(...){return SettingsStatus::IoError;}
    }
    SettingsStatus TabletSelection(const GUID& revision,std::wstring_view reader,std::wstring_view target)noexcept{
        try{
            std::lock_guard guard(lock_);Refresh();
            if(!SameRevision(revision,revision_))return SettingsStatus::Stale;
            auto proposed=app::TabletDeviceSelection(snapshot_,reader,target);
            if(!proposed)return SettingsStatus::Invalid;
            auto result=StatusOf(store_.Commit(snapshot_,*proposed));
            if(result==SettingsStatus::Ok)Refresh();
            return result;
        }catch(...){return SettingsStatus::IoError;}
    }
    SettingsStatus SetOverlayFlag(const GUID& revision,UiRuntimeOp op,bool& changed)noexcept{
        changed=false;
        try{
            std::lock_guard guard(lock_);Refresh();
            if(!IsOverlayWriteOp(uint32_t(op)))return SettingsStatus::Invalid;
            if(!SameRevision(revision,revision_))return SettingsStatus::Stale;
            const auto bit=OverlayComponent(op);
            const char* names[]{"BallEnabled","ArkEnabled","PadEnabled","GamepadEnabled"};
            std::string patch="{\"Version\":2,\"Operation\":\""+std::string(names[bit])+"\",\"Enabled\":"+(OverlayDesired(op)?"true":"false");
            if(bit==1)patch+=",\"Target\":\"\"";
            patch+="}";
            const auto before=snapshot_;
            auto result=StatusOf(store_.Apply(snapshot_,patch));
            if(result==SettingsStatus::Ok){Refresh();changed=app::ClassifySettingsChange(before,snapshot_)!=app::SettingsChange::None;}
            return result;
        }catch(...){return SettingsStatus::IoError;}
    }
    SettingsStatus CommitGamepadGeometry(const GUID& revision,const std::vector<std::string>& patches,bool& changed)noexcept{
        changed=false;
        try{
            std::lock_guard guard(lock_);Refresh();
            if(!SameRevision(revision,revision_))return SettingsStatus::Stale;
            auto proposed=app::ApplyGamepadEditBatch(snapshot_,patches);
            if(!proposed)return SettingsStatus::Invalid;
            if(*proposed==snapshot_)return SettingsStatus::Ok;
            auto result=StatusOf(store_.Commit(snapshot_,*proposed));
            if(result==SettingsStatus::Ok){changed=true;Refresh();}
            return result;
        }catch(...){return SettingsStatus::IoError;}
    }
    bool LocalPatch(std::string_view patch)noexcept{
        try{std::lock_guard guard(lock_);Refresh();
            if(store_.Apply(snapshot_,patch)!=app::SettingsWriteStore::Result::Applied)return false;
            Refresh();return true;
        }catch(...){return false;}
    }
};
class SettingsServer {
    SettingsTransactions transactions_;
    winrt::handle ownership_,stop_,pipe_;
    std::thread worker_;
    DWORD session_{};
    std::function<void()> changed_,localFailed_;
    std::function<std::optional<UiRuntimeReply>(UiRuntimeOp,HANDLE,GUID,DWORD,std::string_view)> runtime_;
    const bool runtimeAvailable_; // immutable capability, not callback storage
    struct LocalEdit {uint64_t epoch;std::string patch;};
    std::mutex queueLock_,orderLock_;
    std::condition_variable queueWake_;
    std::deque<LocalEdit> pending_;
    std::thread localWorker_;
    std::atomic<uint64_t> epoch_{1};
    std::atomic_uint localFailures_{};
    std::atomic_bool shutdownFault_{},admissionsClosed_{};
    bool queueClosing_{};
    // Closing admission and counting admitted callbacks share one short lock.
    // Never hold it across owner calls (which may wait for a UI response).
    std::mutex callbackLock_;
    unsigned activeCallbacks_{};
    struct CallbackLease {
        SettingsServer& server;
        bool admitted{};
        explicit CallbackLease(SettingsServer& value)noexcept:server(value){
            std::lock_guard guard(server.callbackLock_);
            if(!server.admissionsClosed_.load()){++server.activeCallbacks_;admitted=true;}
        }
        ~CallbackLease(){if(admitted){std::lock_guard guard(server.callbackLock_);--server.activeCallbacks_;}}
        CallbackLease(const CallbackLease&)=delete;
        CallbackLease& operator=(const CallbackLease&)=delete;
        explicit operator bool()const noexcept{return admitted;}
    };
    void Notify(const std::function<void()>& callback)noexcept{
        CallbackLease lease(*this);
        if(lease&&callback)try{callback();}catch(...){shutdownFault_=true;}
    }
    std::optional<UiRuntimeReply> CallRuntime(UiRuntimeOp op,HANDLE stop,GUID token,DWORD pid,std::string_view body){
        CallbackLease lease(*this);
        return lease&&runtime_?runtime_(op,stop,token,pid,body):std::optional<UiRuntimeReply>{};
    }
    bool JoinWithin(std::thread& worker,ULONGLONG deadline,bool unlimited)noexcept{
        if(!worker.joinable())return true;
        const auto now=GetTickCount64();
        const DWORD remaining=unlimited?INFINITE:now>=deadline?0:DWORD(deadline-now);
        if(WaitForSingleObject(worker.native_handle(),remaining)!=WAIT_OBJECT_0)return false;
        worker.join(); // actual thread exit, not merely a cancelled operation
        return true;
    }
    void CloseChecked(winrt::handle& value)noexcept{
        if(value&&!CloseHandle(value.detach()))shutdownFault_=true;
    }
    struct IoEvent {
        SettingsServer& server;
        winrt::handle event{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
        ~IoEvent(){server.CloseChecked(event);}
    };
    // orderLock_ serializes disk transactions. queueLock_ is never held
    // during disk I/O, so the overlay UI cannot block on a file flush.
    void DrainLocalLocked()noexcept{
        std::deque<LocalEdit> batch;
        {std::lock_guard guard(queueLock_);batch.swap(pending_);}
        for(auto& edit:batch){
            if(edit.epoch!=epoch_.load()||!transactions_.LocalPatch(edit.patch)){shutdownFault_=true;if(localFailures_.fetch_add(1)==0)Notify(localFailed_);}
        }
    }
    void LocalLoop()noexcept{
        try{
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
            for(;;){
                {std::unique_lock lock(queueLock_);queueWake_.wait(lock,[&]{return queueClosing_||!pending_.empty();});
                 if(queueClosing_&&pending_.empty())break;}
                std::lock_guard order(orderLock_);DrainLocalLocked();
            }
        }catch(...){shutdownFault_=true;std::lock_guard guard(queueLock_);localFailures_+=unsigned(pending_.size());pending_.clear();queueClosing_=true;}
    }
    std::pair<SettingsFrame,std::string> HandleOrdered(SettingsFrame request,std::string_view body)noexcept{
        std::lock_guard order(orderLock_);
        if(admissionsClosed_.load()){
            SettingsFrame reply{};reply.code=uint32_t(SettingsStatus::IoError);return {reply,{}};
        }
        DrainLocalLocked();
        app::SettingsChange change=app::SettingsChange::Input;
        auto result=transactions_.Handle(request,body,&change);
        if(request.code!=uint32_t(SettingsOp::Read)&&result.first.code==uint32_t(SettingsStatus::Ok)&&change==app::SettingsChange::Input){
            ++epoch_; // previously loaded overlays may not overwrite this remote commit
        }
        return result;
    }
    bool Complete(OVERLAPPED& ov,DWORD& count,DWORD timeout)noexcept{
        HANDLE events[]{stop_.get(),ov.hEvent};
        if(WaitForMultipleObjects(2,events,FALSE,timeout)==WAIT_OBJECT_0+1)
            return GetOverlappedResult(pipe_.get(),&ov,&count,FALSE)!=FALSE;
        if(!CancelIoEx(pipe_.get(),&ov)&&GetLastError()!=ERROR_NOT_FOUND)shutdownFault_=true;
        DWORD ignored{};GetOverlappedResult(pipe_.get(),&ov,&ignored,TRUE);return false;
    }
    bool Connect()noexcept{
        IoEvent scoped{*this};auto& event=scoped.event;
        if(!event)return false;
        OVERLAPPED ov{};ov.hEvent=event.get();
        if(ConnectNamedPipe(pipe_.get(),&ov))return true;
        const DWORD error=GetLastError();
        if(error==ERROR_PIPE_CONNECTED)return true;
        DWORD n{};return error==ERROR_IO_PENDING&&Complete(ov,n,INFINITE);
    }
    bool Transfer(void* bytes,DWORD length,bool write)noexcept{
        auto* data=static_cast<BYTE*>(bytes);
        IoEvent scoped{*this};auto& event=scoped.event;
        if(!event)return false;
        const ULONGLONG deadline=GetTickCount64()+3000;
        while(length){
            if(WaitForSingleObject(stop_.get(),0)==WAIT_OBJECT_0)return false;
            const auto now=GetTickCount64();if(now>=deadline)return false;
            if(!ResetEvent(event.get())){shutdownFault_=true;return false;}
            OVERLAPPED ov{};ov.hEvent=event.get();DWORD n{};
            BOOL ok=write?WriteFile(pipe_.get(),data,length,&n,&ov):ReadFile(pipe_.get(),data,length,&n,&ov);
            if(!ok&&(GetLastError()!=ERROR_IO_PENDING||!Complete(ov,n,DWORD(deadline-now))))return false;
            if(!n||n>length)return false;
            data+=n;length-=n;
        }return true;
    }
    void Serve()noexcept{
        try{
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
            while(WaitForSingleObject(stop_.get(),0)!=WAIT_OBJECT_0){
                if(!Connect()){if(WaitForSingleObject(stop_.get(),0)!=WAIT_OBJECT_0)shutdownFault_=true;break;}
                DWORD clientSession{},clientPid{};SettingsFrame request{};
                if(GetNamedPipeClientSessionId(pipe_.get(),&clientSession)&&clientSession==session_&&GetNamedPipeClientProcessId(pipe_.get(),&clientPid)&&clientPid&&
                    Transfer(&request,sizeof(request),false)&&ValidRequest(request)){
                    std::string body(request.length,'\0');
                    if(body.empty()||Transfer(body.data(),request.length,false)){
                        SettingsFrame reply{};std::string payload;
                        if(IsOverlayWriteOp(request.code)){
                            reply.code=uint32_t(SettingsStatus::Invalid);
                            // Owner admits only an available, safe layout-only component.
                            // It does not mutate the overlay or hold the disk lock.
                            auto op=static_cast<UiRuntimeOp>(request.code);
                            auto admitted=runtimeAvailable_&&!admissionsClosed_.load()?CallRuntime(op,stop_.get(),GUID{},clientPid,{}):std::optional<UiRuntimeReply>{};
                            if(admitted&&admitted->state==1){
                                bool changed=false;
                                {
                                    std::lock_guard order(orderLock_);
                                    if(!admissionsClosed_.load()){
                                        DrainLocalLocked();
                                        reply.code=uint32_t(transactions_.SetOverlayFlag(request.revision,op,changed));
                                        if(reply.code==uint32_t(SettingsStatus::Ok)&&changed)++epoch_;
                                    }
                                }
                                if(reply.code==uint32_t(SettingsStatus::Ok)){
                                    if(changed)Notify(changed_);
                                    // Durable settings acknowledgement, not a window visibility claim.
                                    payload.push_back(char(OverlayDesired(op)?3:1));reply.length=1;
                                }
                            }
                        }else if(request.code>=uint32_t(UiRuntimeOp::BeginGamepadEdit)&&request.code<=uint32_t(UiRuntimeOp::CancelGamepadEdit)){
                            reply.code=uint32_t(SettingsStatus::Invalid);
                            const auto op=static_cast<UiRuntimeOp>(request.code);
                            bool admit=runtimeAvailable_&&!admissionsClosed_.load();
                            if(admit&&op==UiRuntimeOp::BeginGamepadEdit){
                                const auto current=ReadForEdit().first;
                                admit=current.code==uint32_t(SettingsStatus::Ok)&&SameRevision(current.revision,request.revision);
                                if(!admit)reply.code=current.code==uint32_t(SettingsStatus::Ok)?uint32_t(SettingsStatus::Stale):current.code;
                            }
                            if(admit){
                                auto state=CallRuntime(op,stop_.get(),request.revision,clientPid,body);
                                if(state&&state->state==1&&state->title.empty()){
                                    if(op==UiRuntimeOp::BeginGamepadEdit&&!state->gamepadEdit&&!SameRevision(state->token,GUID{})){
                                        reply.code=uint32_t(SettingsStatus::Ok);reply.revision=state->token;
                                    }else if(op==UiRuntimeOp::CommitGamepadEdit&&state->gamepadEdit&&SameRevision(state->token,GUID{})){
                                        const auto& draft=*state->gamepadEdit;
                                        reply.code=uint32_t(CommitGamepadGeometry(draft.revision,draft.patches,draft.epoch));
                                    }else if(op==UiRuntimeOp::CancelGamepadEdit&&!state->gamepadEdit&&SameRevision(state->token,GUID{})){
                                        reply.code=uint32_t(SettingsStatus::Ok);
                                    }
                                    if(reply.code==uint32_t(SettingsStatus::Ok)){payload.push_back(char(1));reply.length=1;}
                                }
                            }
                        }else if(request.code>=uint32_t(UiRuntimeOp::BeginPhysicalRecording)&&request.code<=uint32_t(UiRuntimeOp::EndPhysicalRecording)){
                            reply.code=uint32_t(SettingsStatus::Invalid);
                            if(runtimeAvailable_&&!admissionsClosed_.load()){
                                const auto op=static_cast<UiRuntimeOp>(request.code);
                                if(op!=UiRuntimeOp::BeginPhysicalRecording||(body.size()==1&&(body[0]==1||body[0]==2))){
                                    auto state=CallRuntime(op,stop_.get(),request.revision,clientPid,body);
                                    if(state&&ValidRecordingReply(op,*state)){
                                        reply.code=uint32_t(SettingsStatus::Ok);reply.revision=state->token;
                                        payload.push_back(char(state->state));payload+=state->title;reply.length=uint32_t(payload.size());
                                    }
                                }
                            }
                        }else if(request.code>=uint32_t(UiRuntimeOp::BeginTabletScan)&&request.code<=uint32_t(UiRuntimeOp::EndTabletScan)){
                            reply.code=uint32_t(SettingsStatus::Invalid);
                            const auto op=static_cast<UiRuntimeOp>(request.code);
                            bool admit=runtimeAvailable_&&!admissionsClosed_.load();
                            if(admit&&op==UiRuntimeOp::BeginTabletScan){
                                const auto current=ReadForEdit().first;
                                admit=current.code==uint32_t(SettingsStatus::Ok)&&SameRevision(current.revision,request.revision);
                                if(!admit)reply.code=current.code==uint32_t(SettingsStatus::Ok)?uint32_t(SettingsStatus::Stale):current.code;
                            }
                            if(admit){
                                auto state=CallRuntime(op,stop_.get(),request.revision,clientPid,body);
                                if(state&&ValidTabletScanReply(op,*state)){
                                    reply.code=uint32_t(SettingsStatus::Ok);reply.revision=state->token;
                                    payload.push_back(char(state->state));payload+=state->title;reply.length=uint32_t(payload.size());
                                }
                            }
                        }else if(request.code>=uint32_t(UiRuntimeOp::BeginTabletVerification)&&request.code<=uint32_t(UiRuntimeOp::EndTabletVerification)){
                            reply.code=uint32_t(SettingsStatus::Invalid);
                            const auto op=static_cast<UiRuntimeOp>(request.code);
                            bool admit=runtimeAvailable_&&!admissionsClosed_.load();
                            if(admit&&op==UiRuntimeOp::BeginTabletVerification){
                                const auto current=ReadForEdit().first;
                                admit=current.code==uint32_t(SettingsStatus::Ok)&&SameRevision(current.revision,request.revision);
                                if(!admit)reply.code=current.code==uint32_t(SettingsStatus::Ok)?uint32_t(SettingsStatus::Stale):current.code;
                            }
                            if(admit){
                                auto state=CallRuntime(op,stop_.get(),request.revision,clientPid,body);
                                if(state&&ValidTabletVerificationReply(op,*state)){
                                    reply.code=uint32_t(SettingsStatus::Ok);reply.revision=state->token;
                                    payload.push_back(char(state->state));payload+=state->title;reply.length=uint32_t(payload.size());
                                }
                            }
                        }else if(request.code==uint32_t(UiRuntimeOp::SetTabletVolumeMode)){
                            reply.code=uint32_t(SettingsStatus::Invalid);
                            if(runtimeAvailable_&&!admissionsClosed_.load()&&body.size()==1&&uint8_t(body[0])<3){
                                const auto current=ReadForEdit().first;
                                if(current.code!=uint32_t(SettingsStatus::Ok)||!SameRevision(current.revision,request.revision))
                                    reply.code=current.code==uint32_t(SettingsStatus::Ok)?uint32_t(SettingsStatus::Stale):current.code;
                                else{
                                    auto state=CallRuntime(UiRuntimeOp::SetTabletVolumeMode,stop_.get(),request.revision,clientPid,body);
                                    if(state&&state->state==1&&state->title.empty()&&SameRevision(state->token,GUID{})&&!state->gamepadEdit&&!state->tabletSelection&&state->tabletMode&&state->tabletMode->mode==uint8_t(body[0])){
                                        reply.code=uint32_t(CommitScopedTabletMode(*state->tabletMode));
                                        if(reply.code==uint32_t(SettingsStatus::Ok)){payload.push_back(char(1));reply.length=1;}
                                    }
                                }
                            }
                        }else if(request.code==uint32_t(UiRuntimeOp::CommitTabletSelection)){
                            reply.code=uint32_t(SettingsStatus::Invalid);
                            if(runtimeAvailable_&&!admissionsClosed_.load()){
                                auto state=CallRuntime(UiRuntimeOp::CommitTabletSelection,stop_.get(),request.revision,clientPid,body);
                                if(state&&state->state==1&&state->title.empty()&&SameRevision(state->token,GUID{})&&!state->gamepadEdit&&!state->tabletMode&&state->tabletSelection){
                                    reply.code=uint32_t(CommitScopedTabletSelection(*state->tabletSelection));
                                    if(reply.code==uint32_t(SettingsStatus::Ok)){payload.push_back(char(1));reply.length=1;}
                                }
                            }
                        }else if(request.code==uint32_t(UiRuntimeOp::QueryTabletRuntime)){
                            reply.code=uint32_t(SettingsStatus::Invalid);
                            if(runtimeAvailable_&&!admissionsClosed_.load()){
                                auto state=CallRuntime(UiRuntimeOp::QueryTabletRuntime,stop_.get(),request.revision,clientPid,body);
                                if(state&&ValidTabletRuntimeReply(*state)){
                                    reply.code=uint32_t(SettingsStatus::Ok);payload.push_back(char(state->state));
                                    payload+=state->title;reply.length=uint32_t(payload.size());
                                }
                            }
                        }else if(IsUiRuntimeOp(request.code)){
                            reply.code=uint32_t(SettingsStatus::Invalid);
                            if(runtimeAvailable_&&!admissionsClosed_.load()){
                                                                auto op=static_cast<UiRuntimeOp>(request.code);
                                auto state=CallRuntime(op,stop_.get(),request.revision,clientPid,body);
                                if(state&&(op==UiRuntimeOp::ObserveSharedAttempt?ValidSharedAttemptReply(*state):op==UiRuntimeOp::ObserveCaptureInventory?ValidCaptureInventoryReply(*state):(op==UiRuntimeOp::ObserveSharedBackdrop||op==UiRuntimeOp::ObserveRoleSharedBackdrop)?ValidSharedBackdropObservationReply(*state):op==UiRuntimeOp::AcquireSharedBackdrop?ValidSharedBackdropReply(*state):(op==UiRuntimeOp::ObserveBallGlass||op==UiRuntimeOp::ObserveDialGlass||op==UiRuntimeOp::ObserveArkGlass||op==UiRuntimeOp::ObservePadGlass||op==UiRuntimeOp::ObserveGamepadGlass)?ValidBallGlassObservationReply(*state):op==UiRuntimeOp::ReserveBallGlass?ValidBallGlassStyleReply(*state):op==UiRuntimeOp::ObserveGamepadWindows?ValidGamepadObservationReply(*state):op==UiRuntimeOp::QueryGamepadTransition?ValidGamepadTransitionReply(*state):(op==UiRuntimeOp::QueryGamepadNodes||op==UiRuntimeOp::AcknowledgeGamepadRelease)?ValidGamepadNodesReply(*state):IsGamepadVisualOp(op)?ValidGamepadVisualReply(*state):op==UiRuntimeOp::QueryGamepadPresentation?ValidGamepadPresentationReply(*state):op==UiRuntimeOp::AcquireGamepadPresentation?ValidGamepadGrantReply(*state):IsArkVisualOp(op)?ValidArkVisualReply(*state):op==UiRuntimeOp::QueryArkPresentation?ValidArkPresentationReply(*state):op==UiRuntimeOp::AcquireArkPresentation?ValidArkGrantReply(*state):IsPadVisualOp(op)?ValidPadVisualReply(*state):op==UiRuntimeOp::QueryPadPresentation?ValidPadPresentationReply(*state):op==UiRuntimeOp::AcquirePadPresentation?ValidPadGrantReply(*state):IsDialVisualOp(op)?ValidDialVisualReply(*state):IsBallVisualOp(op)?ValidBallVisualReply(*state):op==UiRuntimeOp::AcquireBallPresentation?ValidBallGrantReply(*state):op==UiRuntimeOp::QueryBallPresentation?ValidBallPresentationReply(*state):op==UiRuntimeOp::QueryDialPresentation?ValidDialPresentationReply(*state):op==UiRuntimeOp::AcquireDialPresentation?ValidDialGrantReply(*state):IsCenterEventOp(op)?ValidCenterEventReply(op,*state):IsMediaOp(op)?ValidMediaReply(op,*state):ValidUiRuntimeState(op,state->state))){
                                    reply.code=uint32_t(SettingsStatus::Ok);payload.push_back(char(state->state));
                                    if(IsMediaOp(op)||IsCenterEventOp(op)||op==UiRuntimeOp::QueryBallPresentation||op==UiRuntimeOp::AcquireBallPresentation||op==UiRuntimeOp::QueryDialPresentation||op==UiRuntimeOp::AcquireDialPresentation||IsBallVisualOp(op)||IsDialVisualOp(op)||IsPadVisualOp(op)||op==UiRuntimeOp::QueryPadPresentation||op==UiRuntimeOp::AcquirePadPresentation||IsArkVisualOp(op)||op==UiRuntimeOp::QueryArkPresentation||op==UiRuntimeOp::AcquireArkPresentation||IsGamepadVisualOp(op)||op==UiRuntimeOp::QueryGamepadPresentation||op==UiRuntimeOp::AcquireGamepadPresentation||op==UiRuntimeOp::QueryGamepadNodes||op==UiRuntimeOp::QueryGamepadTransition||op==UiRuntimeOp::AcknowledgeGamepadRelease||op==UiRuntimeOp::ObserveGamepadWindows||op==UiRuntimeOp::ReserveBallGlass||op==UiRuntimeOp::ObserveBallGlass||op==UiRuntimeOp::ObserveDialGlass||op==UiRuntimeOp::ObserveArkGlass||op==UiRuntimeOp::ObservePadGlass||op==UiRuntimeOp::ObserveGamepadGlass||op==UiRuntimeOp::AcquireSharedBackdrop||op==UiRuntimeOp::ObserveSharedBackdrop||op==UiRuntimeOp::ObserveRoleSharedBackdrop||op==UiRuntimeOp::ObserveCaptureInventory||op==UiRuntimeOp::ObserveSharedAttempt){reply.revision=state->token;payload+=state->title;}
                                    reply.length=uint32_t(payload.size());
                                }
                            }
                        }else{
                            auto result=HandleOrdered(request,body);
                            reply=result.first;payload=std::move(result.second);
                            if(request.code!=uint32_t(SettingsOp::Read)&&reply.code==uint32_t(SettingsStatus::Ok))Notify(changed_);
                        }
                        if(Transfer(&reply,sizeof(reply),true)&&!payload.empty())Transfer(payload.data(),reply.length,true);
                        // A reply acknowledgment keeps the final bytes alive until
                        // the client has read them; a hung client has a fixed timeout.
                        BYTE ack{};Transfer(&ack,1,false);
                    }
                }
                if(!DisconnectNamedPipe(pipe_.get())&&GetLastError()!=ERROR_PIPE_NOT_CONNECTED)shutdownFault_=true;
            }
        }catch(...){shutdownFault_=true;}
    }
public:
    SettingsServer(const std::filesystem::path& path,std::function<void()> changed={},std::wstring suffix=L"",std::function<void()> localFailed={},bool nativeDefaults=false,std::function<std::optional<UiRuntimeReply>(UiRuntimeOp,HANDLE,GUID,DWORD,std::string_view)> runtime={}):transactions_(path),changed_(std::move(changed)),localFailed_(std::move(localFailed)),runtime_(std::move(runtime)),runtimeAvailable_(bool(runtime_)){
        // Cooperating legacy clients must take this same exclusive file lock.
        if(!path.parent_path().empty())std::filesystem::create_directories(path.parent_path());
        auto lock=path;lock+=L".writer.lock";
        ownership_.attach(CreateFileW(lock.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!ownership_||ownership_.get()==INVALID_HANDLE_VALUE){ownership_.detach();winrt::throw_last_error();}
        app::SettingsWriteStore initial(path);if(!initial.InitializeMissing(nativeDefaults))throw std::runtime_error("settings initialization failed");
        SettingsFrame read{};read.code=uint32_t(SettingsOp::Read);
        if(transactions_.Handle(read,{}).first.code!=uint32_t(SettingsStatus::Ok))throw std::runtime_error("settings snapshot unavailable");
        HANDLE raw{};winrt::check_bool(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&raw));winrt::handle token{raw};
        DWORD size{};GetTokenInformation(raw,TokenUser,nullptr,0,&size);std::vector<BYTE> user(size);
        winrt::check_bool(GetTokenInformation(raw,TokenUser,user.data(),size,&size));
        PWSTR text{};winrt::check_bool(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid,&text));
        std::unique_ptr<void,decltype(&LocalFree)> sid(text,LocalFree);
        winrt::check_bool(ProcessIdToSessionId(GetCurrentProcessId(),&session_));
        name_=L"\\\\.\\pipe\\TouchToys.Settings.v2."+std::to_wstring(session_)+L"."+text+suffix;
        auto acl=std::wstring(L"D:P(A;;GA;;;")+text+L")";
        PSECURITY_DESCRIPTOR descriptor{};
        winrt::check_bool(ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(),SDDL_REVISION_1,&descriptor,nullptr));
        std::unique_ptr<void,decltype(&LocalFree)> sd(descriptor,LocalFree);
        SECURITY_ATTRIBUTES sa{sizeof(sa),descriptor,FALSE};
        stop_.attach(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!stop_)winrt::throw_last_error();
        HANDLE pipe=CreateNamedPipeW(name_.c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE|PIPE_REJECT_REMOTE_CLIENTS,1,65536,65536,0,&sa);
        if(pipe==INVALID_HANDLE_VALUE)winrt::throw_last_error();pipe_.attach(pipe);
        localWorker_=std::thread([this]{LocalLoop();});
        try{worker_=std::thread([this]{Serve();});}
        catch(...){CloseLocal();throw;}
    }
    ~SettingsServer(){
        // A timeout is not permission to destroy state still in use. The
        // owner must remain alive until both workers actually leave; no detach.
        StopAndDrain(INFINITE);
        if(worker_.joinable())worker_.join();
        if(localWorker_.joinable())localWorker_.join();
        CloseChecked(pipe_);CloseChecked(stop_);CloseChecked(ownership_);
    }
    // Terminal owner-thread operation: no new local queue admission, stop
    // IPC, join in-flight transactions, drain accepted local edits.
    void BeginShutdown()noexcept{
        {std::lock_guard guard(callbackLock_);admissionsClosed_=true;}
        {std::lock_guard guard(queueLock_);queueClosing_=true;}
        queueWake_.notify_one();
        if(stop_&&!SetEvent(stop_.get()))shutdownFault_=true;
    }
    bool CallbacksDisconnected()noexcept{
        std::lock_guard guard(callbackLock_);
        return admissionsClosed_.load()&&!activeCallbacks_;
    }
    // Once sealed and quiescent, remove all owner captures even if the
    // threads are still completing detached disk/pipe work. Never destroy
    // a callable while an admitted invocation may be using it.
    bool ReleaseOwnerCallbacks()noexcept{
        decltype(changed_) changed,failed;
        decltype(runtime_) runtime;
        {
            std::lock_guard guard(callbackLock_);
            if(!admissionsClosed_.load()||activeCallbacks_)return false;
            changed.swap(changed_);failed.swap(localFailed_);runtime.swap(runtime_);
        }
        // Destruct captures on the owner thread, outside the admission lock.
        return true;
    }
    // One deadline for both worker exit proofs. Failure is sticky; in
    // particular a later exit cannot retroactively certify a timed-out stop.
    bool StopAndDrain(DWORD budget=2000)noexcept{
        BeginShutdown();
        const bool unlimited=budget==INFINITE;
        const auto deadline=GetTickCount64()+budget;
        const bool pipeExited=JoinWithin(worker_,deadline,unlimited);
        const bool localExited=JoinWithin(localWorker_,deadline,unlimited);
        if(!pipeExited||!localExited||!CallbacksDisconnected()){
            shutdownFault_=true;
            return false; // retain handles, exclusive writer lock and callbacks
        }
        // Overlapped I/O and accepted disk writes have left both worker threads.
        CloseChecked(pipe_);CloseChecked(stop_);
        std::lock_guard guard(queueLock_);
        const bool drained=pending_.empty()&&!shutdownFault_.load();
        if(drained)CloseChecked(ownership_);
        return drained&&!ownership_&&!shutdownFault_.load();
    }
    void CloseLocal()noexcept{
        {std::lock_guard guard(queueLock_);queueClosing_=true;}
        queueWake_.notify_one();if(localWorker_.joinable())localWorker_.join();
    }
    uint64_t Epoch()const noexcept{return epoch_.load();}
    unsigned TakeLocalFailures()noexcept{return localFailures_.exchange(0);}
    // Explicit settings editor, not an overlay edit. Use exact revision and
    // patch the current snapshot inside the ordered transaction.
    std::pair<SettingsFrame,std::string> ReadForEdit()noexcept{
        SettingsFrame read{};read.code=uint32_t(SettingsOp::Read);
        return HandleOrdered(read,{});
    }
    SettingsStatus CommitNativeSettings(const GUID& revision,const app::NativeSettingsEdit& edit,bool allowSharedAppearance=false)noexcept{
        SettingsStatus result{};app::SettingsChange changed=app::SettingsChange::None;
        {
            std::lock_guard order(orderLock_);if(admissionsClosed_.load())return SettingsStatus::IoError;DrainLocalLocked();
            result=transactions_.EditNativeSettings(revision,edit,changed,allowSharedAppearance);
            if(result==SettingsStatus::Ok&&changed==app::SettingsChange::Input)++epoch_;
        }
        if(result==SettingsStatus::Ok&&changed!=app::SettingsChange::None)Notify(changed_);
        return result;
    }
    SettingsStatus CommitNativeReplacement(const GUID& revision,std::optional<std::string_view> importing,bool preserveLaunchers,bool authorized)noexcept{
        if(!authorized)return SettingsStatus::Invalid;
        SettingsStatus result{};
        {
            std::lock_guard order(orderLock_);if(admissionsClosed_.load())return SettingsStatus::IoError;DrainLocalLocked();
            result=transactions_.ReplaceNative(revision,importing,preserveLaunchers);
            if(result==SettingsStatus::Ok)++epoch_;
        }
        if(result==SettingsStatus::Ok)Notify(changed_);
        return result;
    }
    SettingsStatus CommitLauncherEdit(const GUID& revision,const app::LauncherEdit& edit)noexcept{
        SettingsStatus result{};
        {
            std::lock_guard order(orderLock_);if(admissionsClosed_.load())return SettingsStatus::IoError;DrainLocalLocked();
            result=transactions_.EditLauncher(revision,edit);
        }
        if(result==SettingsStatus::Ok)Notify(changed_);
        return result;
    }
    SettingsStatus CommitScopedTabletMode(const app::TabletModeCommit& edit)noexcept{
        if(admissionsClosed_.load()||!edit.Live()||edit.mode>=3)return SettingsStatus::Invalid;
        auto [frame,raw]=ReadForEdit();
        if(frame.code!=uint32_t(SettingsStatus::Ok))return static_cast<SettingsStatus>(frame.code);
        if(!SameRevision(frame.revision,edit.revision))return SettingsStatus::Stale;
        auto proposed=app::EditTabletVolumePreference(std::move(raw),edit.mode);
        if(!proposed)return SettingsStatus::Invalid;
        // Block preference requires a valid selected topology, but never starts
        // the elevated helper. None/Restore remain available without hardware.
        if(edit.mode==1){
            try{
                using namespace touchtoys::input;
                auto node=TabletReaderNode(proposed->reader);
                auto identity=node?ReadTabletDeviceIdentity(*node):std::nullopt;
                if(!identity||!TabletScanReaderAllowed(*identity,TabletReaderDescriptor(proposed->reader))||
                    !ValidateTabletVolumeTarget(proposed->reader,proposed->target))return SettingsStatus::Invalid;
            }catch(...){return SettingsStatus::Invalid;}
        }
        bool changed=false;SettingsStatus result{};
        {
            std::lock_guard order(orderLock_);
            if(admissionsClosed_.load()||WaitForSingleObject(stop_.get(),0)!=WAIT_TIMEOUT)return SettingsStatus::IoError;
            DrainLocalLocked();
            if(edit.epoch!=epoch_.load())return SettingsStatus::Stale;
            if(!edit.Live())return SettingsStatus::Invalid;
            result=transactions_.TabletMode(edit.revision,edit.mode,changed);
            if(result==SettingsStatus::Ok&&changed)++epoch_;
        }
        if(result==SettingsStatus::Ok&&changed)Notify(changed_);
        return result;
    }
    // Settings pipe worker: fresh hardware check without holding the owner thread.
    SettingsStatus CommitScopedTabletSelection(const app::TabletSelectionCommit& selection)noexcept{
        if(admissionsClosed_.load()||!selection.Live()||!app::RevalidateTabletCandidate(selection.pair))return SettingsStatus::Invalid;
        SettingsStatus result{};
        {
            std::lock_guard order(orderLock_);
            if(admissionsClosed_.load()||WaitForSingleObject(stop_.get(),0)!=WAIT_TIMEOUT)return SettingsStatus::IoError;
            DrainLocalLocked();
            if(selection.epoch!=epoch_.load())return SettingsStatus::Stale;
            if(!selection.Live())return SettingsStatus::Invalid;
            result=transactions_.TabletSelection(selection.revision,selection.pair.path,selection.pair.target);
            if(result==SettingsStatus::Ok)++epoch_;
        }
        if(result==SettingsStatus::Ok)Notify(changed_);
        return result;
    }
    SettingsStatus CommitTabletSelection(const GUID& revision,std::wstring_view reader,std::wstring_view target)noexcept{
        SettingsStatus result{};
        {
            std::lock_guard order(orderLock_);if(admissionsClosed_.load())return SettingsStatus::IoError;DrainLocalLocked();
            result=transactions_.TabletSelection(revision,reader,target);
            if(result==SettingsStatus::Ok)++epoch_;
        }
        if(result==SettingsStatus::Ok)Notify(changed_);
        return result;
    }
    bool QueueLocalPatch(std::string patch,uint64_t expectedEpoch)noexcept{
        if(patch.empty()||patch.size()>4096||expectedEpoch!=epoch_.load())return false;
        try{
            {std::lock_guard guard(queueLock_);
             if(admissionsClosed_.load()||queueClosing_||pending_.size()>=64||expectedEpoch!=epoch_.load())return false;
             pending_.push_back({expectedEpoch,std::move(patch)});}
            queueWake_.notify_one();return true;
        }catch(...){return false;}
    }
    // Called only from the settings worker after scoped editor admission.
    // Never call from the owner/UI thread: this serializes disk I/O.
    SettingsStatus CommitGamepadGeometry(const GUID& revision,const std::vector<std::string>& patches,uint64_t expectedEpoch=0)noexcept{
        bool changed=false;SettingsStatus result=SettingsStatus::IoError;
        {
            std::lock_guard order(orderLock_);
            if(admissionsClosed_.load())return result;
            DrainLocalLocked();
            if(expectedEpoch&&expectedEpoch!=epoch_.load())return SettingsStatus::Stale;
            result=transactions_.CommitGamepadGeometry(revision,patches,changed);
            if(result==SettingsStatus::Ok&&changed)++epoch_;
        }
        if(result==SettingsStatus::Ok&&changed)Notify(changed_);
        return result;
    }
    // Test/barrier use only. UI uses QueueLocalPatch, never this blocking path.
    void FlushLocal(){std::lock_guard order(orderLock_);DrainLocalLocked();}
    const std::wstring& Name()const noexcept{return name_;}
    bool LocalPatch(std::string_view patch)noexcept{std::lock_guard order(orderLock_);if(admissionsClosed_.load())return false;DrainLocalLocked();return transactions_.LocalPatch(patch);}
private:
    std::wstring name_;
};
}