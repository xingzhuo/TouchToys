#pragma once
#include "tablet_buttons.h"
#include "tablet_verifier.h"
#include "tablet_hid_paths.h"
#include "tablet_audio.h"
#include "desktop_gate.h"
#include "join_within.h"
#include "relay_admission.h"
#include "overlapped_read_guard.h"
#include <hidsdi.h>
#include <hidpi.h>
#include <thread>
#include <mutex>
#include <deque>
#include <memory>
#include <optional>
#include <atomic>
namespace touchtoys::input {
class TabletHidObserver {
    struct Handle{
        HANDLE value{};
        std::atomic_bool* fault{};
        explicit Handle(HANDLE h=nullptr,std::atomic_bool* f=nullptr):value(h),fault(f){}
        void Close()noexcept{if(value&&value!=INVALID_HANDLE_VALUE&&!CloseHandle(value)&&fault)fault->store(true);value=nullptr;}
        ~Handle(){Close();}
        explicit operator bool()const{return value&&value!=INVALID_HANDLE_VALUE;}
        Handle(const Handle&)=delete;
    };
    std::atomic_bool stopFault_{},stopRequested_{};
    Handle stop_{nullptr,&stopFault_};
    bool attempted_{};
    SupervisorAdmission supervisor_;
    std::thread thread_;
    std::mutex mutex_;
    std::shared_ptr<const std::atomic_bool> relayPermit_;
    std::shared_ptr<std::atomic_bool> connection_;
    HWND target_{};
    TabletVolumeMode mode_{};
    std::atomic_bool audioFailed_{};
    TabletBlockMailbox blockSamples_;
    std::shared_ptr<TabletVerificationSession> verification_;
public:
    struct Event{unsigned index;std::shared_ptr<const std::atomic_bool> permit;};
private:
    std::deque<Event> pending_;
    std::atomic<DWORD> error_{};
    std::atomic_bool connected_{};
    bool Live()const noexcept{return !stopFault_&&relayPermit_&&relayPermit_->load()&&RelayAdmission{&stopRequested_,stop_.value,supervisor_}.Open();}
    bool VerificationFinished(){return verification_&&verification_->Finished();}
    void RevokeLocked()noexcept{
        stopRequested_=true;target_=nullptr;
        if(connection_)connection_->store(false);
        pending_.clear();blockSamples_.Clear();
        if(stop_&&!SetEvent(stop_.value))stopFault_=true;
    }
    void ReportStatusLocked()noexcept{if(target_&&!PostMessageW(target_,StatusMessage,0,0)){stopFault_=true;RevokeLocked();}}
    void ReportStatus()noexcept{std::lock_guard lock(mutex_);ReportStatusLocked();}
    void Disconnect()noexcept{
        std::lock_guard lock(mutex_);
        if(connection_)connection_->store(false);
        blockSamples_.Clear();connection_.reset();pending_.clear();const bool was=connected_.exchange(false);if(was)ReportStatusLocked();
    }
    bool Push(unsigned index)noexcept{try{
        std::lock_guard lock(mutex_);
        if(!target_||!connection_||!connection_->load()||!Live()||pending_.size()>=32)return false;
        const bool notify=pending_.empty();pending_.push_back({index,connection_});
        if(notify&&!PostMessageW(target_,Message,0,0)){stopFault_=true;RevokeLocked();return false;}
        return true;
    }catch(...){return false;}}
    void Read(const std::wstring& path){
        if(!Live())return;
        Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr),&stopFault_);
        if(!file){error_=GetLastError();return;}
        if(!Live())return;
        PHIDP_PREPARSED_DATA raw{};
        if(!HidD_GetPreparsedData(file.value,&raw)){error_=GetLastError();return;}
        struct Parsed{PHIDP_PREPARSED_DATA value;std::atomic_bool& fault;~Parsed(){if(!HidD_FreePreparsedData(value))fault.store(true);}} parsed{raw,stopFault_};
        if(!Live())return;
        HIDP_CAPS caps{};
        if(HidP_GetCaps(raw,&caps)!=HIDP_STATUS_SUCCESS||caps.UsagePage!=1||caps.Usage!=13||
            !caps.InputReportByteLength||caps.InputReportByteLength>4096){error_=ERROR_INVALID_DATA;return;}
        const ULONG max=HidP_MaxUsageListLength(HidP_Input,0,raw);
        if(!max||max>1024){error_=ERROR_INVALID_DATA;return;}
        Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr),&stopFault_);
        if(!event){error_=GetLastError();return;}
        std::vector<UCHAR> report(caps.InputReportByteLength);
        std::vector<USAGE_AND_PAGE> usages(max);
        TabletGestures gestures;TabletReportMasks masks;DesktopGate desktop;
        // Establish neutral for every report ID that can carry one of our three
        // buttons. A report from an unrelated collection is not neutral proof.
        USHORT capCount=caps.NumberInputButtonCaps;
        if(!capCount||capCount>1024){error_=ERROR_INVALID_DATA;return;}
        std::vector<HIDP_BUTTON_CAPS> buttonCaps(capCount);
        if(HidP_GetButtonCaps(HidP_Input,buttonCaps.data(),&capCount,raw)!=HIDP_STATUS_SUCCESS||capCount>buttonCaps.size()){
            error_=ERROR_INVALID_DATA;return;
        }
        uint8_t supported=0;
        for(USHORT i=0;i<capCount;++i){
            const auto& button=buttonCaps[i];
            for(USHORT usage:{USHORT(0x81),USHORT(0xe9),USHORT(0xea)}){
                const auto bit=TabletUsageMask(button.UsagePage,usage);
                if(!bit)continue;
                const bool matches=button.IsRange?(usage>=button.Range.UsageMin&&usage<=button.Range.UsageMax):usage==button.NotRange.Usage;
                if(matches){masks.Require(button.ReportID);supported|=bit;}
            }
        }
        if(supported!=7){error_=ERROR_NOT_SUPPORTED;return;}
        {std::lock_guard lock(mutex_);if(!Live())return;connection_=std::make_shared<std::atomic_bool>(true);connected_=true;error_=0;}
        ReportStatus();
        TabletVolumePolicy policy(mode_);
        TabletAudioSequence audioSequence;
        TabletAudioEndpoint audio;
        unsigned currentMask=0;
        uint64_t sampled=0;
        const bool restoreMode=mode_==TabletVolumeMode::Restore;
        const bool privileged=PrivilegedTabletVolume(mode_);
        auto volumePolicy=[&](uint64_t now)noexcept{
            if(!restoreMode&&!privileged)return;
            const bool safe=Live()&&desktop.CanInteract();
            auto decision=policy.Update(currentMask,now,safe,masks.Ready(),privileged);
            if(privileged){
                bool changed=false;
                {std::lock_guard lock(mutex_);if(!Live())return;changed=blockSamples_.Publish({decision.block,safe&&masks.Ready(),now});}
                if(changed)ReportStatus();
                return;
            }
            if(decision.discard){audioSequence.Discard();return;}
            if(decision.freeze){
                audioSequence.Freeze(now);
                if(!audioSequence.Frozen()&&!audioFailed_.exchange(true))ReportStatus();
            }
            if(decision.restore){
                auto snapshot=audioSequence.Release();
                if(snapshot&&Live()&&desktop.CanInteract()){
                    const bool failed=!audio.Restore(*snapshot,desktop,[&]{return Live();});
                    if(audioFailed_.exchange(failed)!=failed)ReportStatus();
                }
                sampled=now;
            }
            if(decision.sample&&Live()&&(!sampled||now-sampled>=50)){
                sampled=now;auto snapshot=audio.Capture(now);
                const bool failed=!snapshot;
                if(audioFailed_.exchange(failed)!=failed)ReportStatus();
                audioSequence.Sample(std::move(snapshot));
            }
        };
        bool delivery=true;
        auto emit=[&](unsigned slot){if(delivery&&desktop.CanInteract())delivery=Push(slot);else delivery=false;};
        while(Live()&&delivery&&!VerificationFinished()){
            if(!ResetEvent(event.value)){stopFault_=true;break;}
            OVERLAPPED ov{};ov.hEvent=event.value;DWORD n{};
            OverlappedReadGuard readGuard(file.value,ov,stopFault_);
            if(!Live())break;
            BOOL completed=ReadFile(file.value,report.data(),DWORD(report.size()),&n,&ov);
            if(!completed){
                if(GetLastError()!=ERROR_IO_PENDING){error_=GetLastError();break;}
                readGuard.Pending();
                HANDLE events[]{stop_.value,event.value,supervisor_.owner,supervisor_.stop};
                const DWORD count=supervisor_.owner&&supervisor_.stop?4:2;
                for(;;){
                    const auto wait=WaitForMultipleObjects(count,events,FALSE,(verification_?50:gestures.Pending()?35:(restoreMode||privileged)?50:250));
                    if(wait==WAIT_OBJECT_0+1){completed=GetOverlappedResult(file.value,&ov,&n,FALSE);if(!HasOverlappedIoCompleted(&ov)){stopFault_=true;return;}readGuard.Completed();break;}
                    if(wait!=WAIT_TIMEOUT||!Live()||!desktop.CanInteract()||!delivery||VerificationFinished()){
                        if(wait==WAIT_FAILED)stopFault_=true;
                        // The guard keeps stack storage alive until actual I/O completion.
                        return;
                    }
                    const auto now=GetTickCount64();
                    if(verification_)verification_->Tick(now);
                    else {volumePolicy(now);gestures.Flush(now,emit);}
                }
                if(!completed){error_=GetLastError();break;}
            }
            if(!Live()||!desktop.CanInteract())break;
            if(n!=report.size()){error_=ERROR_INVALID_DATA;break;}
            if(!masks.Required(report[0]))continue;
            ULONG count=max;
            if(HidP_GetUsagesEx(HidP_Input,0,usages.data(),&count,raw,reinterpret_cast<PCHAR>(report.data()),n)!=HIDP_STATUS_SUCCESS||count>max){
                error_=ERROR_INVALID_DATA;break; // don't infer release from malformed reports
            }
            uint8_t mask=0;for(ULONG i=0;i<count;++i)mask|=TabletUsageMask(usages[i].UsagePage,usages[i].Usage);
            currentMask=masks.Update(report[0],mask);
            const auto now=GetTickCount64();
            if(verification_)verification_->Report(currentMask,masks.Ready(),now);
            else {volumePolicy(now);if(masks.Ready())gestures.Update(currentMask,now,emit);}
        }
    }
    void Run(std::wstring preferred)noexcept{
        const HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        struct Apartment{HRESULT hr;~Apartment(){if(SUCCEEDED(hr))CoUninitialize();}} apartment{com};
        if(mode_==TabletVolumeMode::Restore&&FAILED(com)){audioFailed_=true;error_=ERROR_NOT_READY;ReportStatus();return;}
        try{
            // One admitted attempt only. The owner must explicitly restart
            // the reader after a device failure; never poll for recovery.
            if(Live()){
                DesktopGate desktop;
                if(desktop.CanInteract()){
                    auto path=SelectTabletHidPath(TabletHidPaths(),preferred);
                    if(Live()){
                        if(path)Read(*path);else error_=ERROR_NOT_FOUND;
                        ReportStatus();
                        Disconnect();
                    }
                }
            }
        }catch(...){error_=ERROR_UNHANDLED_EXCEPTION;ReportStatus();}
        Disconnect();
        if(verification_&&!verification_->Finished()){
            DesktopGate desktop;
            verification_->Abort(!Live()||!desktop.CanInteract()?TabletVerifyFailure::Unsafe:TabletVerifyFailure::Disconnected);
        }
    }
public:
    static constexpr UINT Message=WM_APP+79,StatusMessage=WM_APP+80;
    ~TabletHidObserver(){Stop();}
    // No HWND, audio policy, relay action queue, or privilege request.
    static bool Verify(std::wstring preferred,std::shared_ptr<TabletVerificationSession> session,std::shared_ptr<const std::atomic_bool> permit)noexcept{
        try{
            if(preferred.empty()||!session||!permit||!permit->load()){if(session)session->Abort(TabletVerifyFailure::Disconnected);return true;}
            TabletHidObserver reader;
            reader.stop_.value=CreateEventW(nullptr,TRUE,FALSE,nullptr);
            if(!reader.stop_){session->Abort(TabletVerifyFailure::Disconnected);return true;}
            reader.relayPermit_=std::move(permit);reader.verification_=session;
            reader.Run(std::move(preferred));
            reader.Stop();return reader.StopConfirmed();
        }catch(...){if(session)session->Abort(TabletVerifyFailure::Disconnected);return false;}
    }
    bool Start(HWND hwnd,std::wstring preferred,std::shared_ptr<const std::atomic_bool> relayPermit,TabletVolumeMode mode=TabletVolumeMode::None,SupervisorAdmission supervisor={}){
        if(!supervisor.Open())return false;
        if(stopRequested_||stopFault_||attempted_||thread_.joinable()||!hwnd||!relayPermit||!relayPermit->load()||(PrivilegedTabletVolume(mode)&&preferred.empty()))return false;
        supervisor_=supervisor;
        attempted_=true;
        stop_.value=CreateEventW(nullptr,TRUE,FALSE,nullptr);if(!stop_)return false;
        target_=hwnd;relayPermit_=std::move(relayPermit);mode_=mode;
        try{thread_=std::thread([this,preferred=std::move(preferred)]{Run(preferred);});return true;}catch(...){Stop();return false;}
    }
    std::optional<Event> Pop(){
        std::lock_guard lock(mutex_);
        if(!Live()||pending_.empty())return {};
        auto event=std::move(pending_.front());pending_.pop_front();return event;
    }
    bool Connected()const noexcept{return connected_.load();}
    DWORD Error()const noexcept{return error_.load();}
    bool AudioFailed()const noexcept{return audioFailed_.load();}
    std::optional<TabletBlockSample> BlockSample(uint64_t now){std::lock_guard lock(mutex_);return Live()?blockSamples_.Read(now):std::nullopt;}
    void RequestStop()noexcept{std::lock_guard lock(mutex_);RevokeLocked();}
    bool StopWithin(DWORD budget)noexcept{
        RequestStop();
        if(!JoinWithin(thread_,budget))return false;
        ReleaseJoined();return true;
    }
    void Stop()noexcept{
        RequestStop();if(thread_.joinable())thread_.join();ReleaseJoined();
    }
private:
    void ReleaseJoined()noexcept{Disconnect();stop_.Close();relayPermit_.reset();verification_.reset();}
public:
    bool StopConfirmed()noexcept{
        std::lock_guard lock(mutex_);
        return !stopFault_.load()&&!thread_.joinable()&&!stop_&&!target_&&!connection_&&pending_.empty()&&!connected_.load()&&!relayPermit_&&!verification_;
    }
};
}