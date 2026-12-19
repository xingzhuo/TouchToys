#pragma once
#include "../input/tablet_hid.h"
#include <commctrl.h>
#include "../app/modal_cancellation.h"
namespace touchtoys::ui {
struct TabletVerifyJob {
    uint64_t started=GetTickCount64();
    std::shared_ptr<input::TabletVerificationSession> session;
    std::shared_ptr<std::atomic_bool> permit=std::make_shared<std::atomic_bool>(true);
    std::atomic_bool done{},cleanupConfirmed{};
    uint64_t uiStepAt=started;
    unsigned uiStep{};
    bool uiTesting{};
    TabletVerifyJob():session(std::make_shared<input::TabletVerificationSession>(started)){}
    void Cancel(input::TabletVerifyFailure why=input::TabletVerifyFailure::None){permit->store(false);session->Abort(why);}
    void Run(std::wstring path)noexcept{
        cleanupConfirmed.store(input::TabletHidObserver::Verify(std::move(path),session,permit),std::memory_order_release);
        done.store(true,std::memory_order_release);
    }
};
inline const wchar_t* TabletVerifyInstruction(unsigned slot)noexcept{
    constexpr const wchar_t* names[]{
        L"Press and release Power once",L"Double-click Power",L"Triple-click Power",L"Hold Power for 0.5–1 second, then release",
        L"Press and release Volume + once",L"Double-click Volume +",L"Triple-click Volume +",L"Hold Volume + for 0.5–1 second, then release",
        L"Press and release Volume - once",L"Double-click Volume -",L"Triple-click Volume -",L"Hold Volume - for 0.5–1 second, then release",
        L"Hold Power, press Volume +, then release both",L"Hold Power, press Volume -, then release both",L"Hold both volume keys, then release both"};
    return slot<15?names[slot]:L"";
}
inline const wchar_t* TabletVerifyReason(input::TabletVerifyFailure why)noexcept{
    using F=input::TabletVerifyFailure;
    switch(why){
    case F::Timeout:return L"Timed out waiting for a report or the requested gesture.";
    case F::UnexpectedMask:return L"An unexpected physical button was observed.";
    case F::UnexpectedGesture:return L"The recognized gesture differed from the requested gesture.";
    case F::Clock:return L"The input clock moved backward.";
    case F::Disconnected:return L"The selected reader is unavailable or the HID report is invalid.";
    case F::Unsafe:return L"The desktop became unsafe or the session was interrupted.";
    default:return L"Verification cancelled.";
    }
}
inline std::wstring TabletVerifyText(input::TabletVerifyProgress p){
    using S=input::TabletVerifyState;
    std::wstring text=L"Completed: "+std::to_wstring(p.step)+L" / 15\nReports: "+std::to_wstring(p.reports)+L"\nKeys: ";
    text+=(p.mask&1)?L"Power down; ":L"Power up; ";
    text+=(p.mask&2)?L"Volume + down; ":L"Volume + up; ";
    text+=(p.mask&4)?L"Volume - down":L"Volume - up";
    text+=L"\n\n";
    if(p.state==S::Waiting){
        text+=L"Warm-up: briefly press and release each of the three buttons, then release all. These reports do not count toward the test.\nObserved: ";
        text+=(p.warmupSeen&1)?L"Power OK; ":L"Power waiting; ";
        text+=(p.warmupSeen&2)?L"Volume + OK; ":L"Volume + waiting; ";
        text+=(p.warmupSeen&4)?L"Volume - OK":L"Volume - waiting";
    }
    else if(p.state==S::Testing){text+=TabletVerifyInstruction(input::TabletVerifyOrder[p.step]);text+=L"\nWait for the next instruction before operating another key.";}
    else if(p.state==S::Passed)text+=L"PASS: all 15 gestures recognized, each followed by full release.";
    else {text+=p.state==S::Failed?L"FAIL: ":L"STOPPED: ";text+=TabletVerifyReason(p.failure);}
    return text;
}
inline HRESULT CALLBACK TabletVerifyCallback(HWND hwnd,UINT msg,WPARAM,LPARAM,LONG_PTR data){
    auto* job=reinterpret_cast<TabletVerifyJob*>(data);
    if(msg==TDN_TIMER||msg==TDN_CREATED){
        if(app::ModalCancellationSession::Cancelled()){
            job->Cancel(input::TabletVerifyFailure::Unsafe);PostMessageW(hwnd,WM_CLOSE,0,0);return S_OK;
        }
        auto progress=job->session->Progress();
        const auto now=GetTickCount64();
        if(progress.state==input::TabletVerifyState::Testing&&(!job->uiTesting||progress.step!=job->uiStep)){
            job->uiTesting=true;job->uiStep=progress.step;job->uiStepAt=now;
        }
        if((progress.state==input::TabletVerifyState::Waiting&&now-job->started>30000)||
            (progress.state==input::TabletVerifyState::Testing&&now-job->uiStepAt>31000)||now-job->started>360000){
            job->Cancel(input::TabletVerifyFailure::Timeout);progress=job->session->Progress();
        }
        auto text=TabletVerifyText(progress);
        SendMessageW(hwnd,TDM_SET_ELEMENT_TEXT,TDE_CONTENT,reinterpret_cast<LPARAM>(text.c_str()));
    }
    return S_OK;
}
inline void ShowTabletVerification(HWND owner,TabletVerifyJob& job){
    if(app::ModalCancellationSession::Cancelled()){job.Cancel(input::TabletVerifyFailure::Unsafe);return;}
    auto text=TabletVerifyText(job.session->Progress());
    TASKDIALOGCONFIG cfg{};cfg.cbSize=sizeof(cfg);cfg.hwndParent=owner;
    cfg.dwFlags=TASKDIALOG_FLAGS(TDF_CALLBACK_TIMER|TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT);
    cfg.dwCommonButtons=TDCBF_CLOSE_BUTTON;
    cfg.pszWindowTitle=L"TouchToys - automatic tablet button verification";
    cfg.pszMainInstruction=L"Follow the instructions; each result is evaluated automatically";
    cfg.pszContent=text.c_str();cfg.pfCallback=TabletVerifyCallback;cfg.lpCallbackData=reinterpret_cast<LONG_PTR>(&job);
    cfg.pszFooter=L"Read-only test. No action bindings run. System volume and power behavior are not blocked. Never hold Power for a forced shutdown.";
    int button{};
    TaskDialogIndirect(&cfg,&button,nullptr,nullptr);
    job.Cancel(app::ModalCancellationSession::Cancelled()?input::TabletVerifyFailure::Unsafe:input::TabletVerifyFailure::None);
    app::ModalCancellationSession::NotifyUnwind();
}
}