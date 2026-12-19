#pragma once
#include "modal_lifecycle_wake.h"
#include <shobjidl.h>
#include <commctrl.h>
namespace touchtoys::app {
// UI thread only, stack-owned by the supervised Panel. No global hooks,
// simulated approval, cross-thread COM calls or additional timer/thread.
class ModalCancellationSession {
public:
    class Scope;
private:
    inline static thread_local ModalCancellationSession* current_{};
    ModalCancellationSession* previous_{};
    HWND panel_{};
    HANDLE owner_{},stop_{};
    Scope* top_{};
    bool fault_{};
public:
    ModalCancellationSession(HWND panel,HANDLE owner,HANDLE stop)noexcept:
        previous_(current_),panel_(panel),owner_(owner),stop_(stop){
        if(owner_&&stop_)current_=this;
    }
    ~ModalCancellationSession(){if(current_==this)current_=previous_;}
    ModalCancellationSession(const ModalCancellationSession&)=delete;
    ModalCancellationSession& operator=(const ModalCancellationSession&)=delete;
    static bool Active()noexcept{return current_!=nullptr;}
    static bool Cancelled()noexcept{
        const auto* s=current_;
        return s&&(WaitForSingleObject(s->owner_,0)!=WAIT_TIMEOUT||WaitForSingleObject(s->stop_,0)!=WAIT_TIMEOUT);
    }
    static void NotifyUnwind()noexcept{
        if(Cancelled()&&current_->panel_&&!PostMessageW(current_->panel_,ModalLifecycleWake::Message,0,0))
            current_->fault_=true;
    }
    bool Confirmed()const noexcept{return !fault_&&!top_;}
    class Scope{
        friend class ModalCancellationSession;
        ModalCancellationSession* session_=current_;
        Scope* previous_{};
        HRESULT(*cancel_)(void*)noexcept{};
        void* context_{};
        bool requested_{};
    public:
        Scope(HRESULT(*cancel)(void*)noexcept,void* context)noexcept:cancel_(cancel),context_(context){
            if(session_){previous_=session_->top_;session_->top_=this;}
        }
        Scope(const Scope&)=delete;
        Scope& operator=(const Scope&)=delete;
        ~Scope(){
            if(session_){
                if(session_->top_==this)session_->top_=previous_;
                else session_->fault_=true;
                NotifyUnwind();
            }
        }
    };
    // Close only the innermost registered API on its owning apartment.
    // A failure is sticky; never interpret forced/unknown unwind as clean.
    static bool CancelCurrent()noexcept{
        if(!Cancelled()||!current_->top_)return false;
        auto* scope=current_->top_;
        if(!scope->requested_){
            scope->requested_=true;
            if(!scope->cancel_||FAILED(scope->cancel_(scope->context_)))current_->fault_=true;
        }
        return true;
    }
};
inline HRESULT ShowCancelableFileDialog(IFileDialog* dialog,HWND owner)noexcept{
    if(!dialog)return E_POINTER;
    const auto cancelled=HRESULT_FROM_WIN32(ERROR_CANCELLED);
    if(ModalCancellationSession::Cancelled())return cancelled;
    ModalCancellationSession::Scope scope([](void* raw)noexcept->HRESULT{
        return static_cast<IFileDialog*>(raw)->Close(HRESULT_FROM_WIN32(ERROR_CANCELLED));
    },dialog);
    if(ModalCancellationSession::Cancelled())return cancelled;
    const auto hr=dialog->Show(owner);
    return ModalCancellationSession::Cancelled()?cancelled:hr;
}
// Existing Yes/No MessageBox cannot always be dismissed via WM_CLOSE.
// Supervised mode uses a cancellable TaskDialog; normal mode remains unchanged.
inline int LifecycleMessageBox(HWND owner,const wchar_t* text,const wchar_t* title,UINT flags){
    if(ModalCancellationSession::Cancelled())return IDCANCEL;
    if(!ModalCancellationSession::Active()||(flags&MB_TYPEMASK)!=MB_YESNO){
        const auto result=MessageBoxW(owner,text,title,flags);
        ModalCancellationSession::NotifyUnwind();
        return ModalCancellationSession::Cancelled()?IDCANCEL:result;
    }
    TASKDIALOGCONFIG cfg{};cfg.cbSize=sizeof(cfg);cfg.hwndParent=owner;
    cfg.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION;cfg.dwCommonButtons=TASKDIALOG_COMMON_BUTTON_FLAGS(TDCBF_YES_BUTTON|TDCBF_NO_BUTTON);
    cfg.pszWindowTitle=title;cfg.pszContent=text;
    cfg.nDefaultButton=(flags&MB_DEFMASK)==MB_DEFBUTTON2?IDNO:IDYES;
    switch(flags&MB_ICONMASK){
    case MB_ICONWARNING:cfg.pszMainIcon=TD_WARNING_ICON;break;
    case MB_ICONERROR:cfg.pszMainIcon=TD_ERROR_ICON;break;
    case MB_ICONINFORMATION:cfg.pszMainIcon=TD_INFORMATION_ICON;break;
    }
    cfg.pfCallback=[](HWND hwnd,UINT message,WPARAM,LPARAM,LONG_PTR)->HRESULT{
        if(message==TDN_CREATED&&ModalCancellationSession::Cancelled())PostMessageW(hwnd,WM_CLOSE,0,0);
        return S_OK;
    };
    int button{};
    const auto hr=TaskDialogIndirect(&cfg,&button,nullptr,nullptr);
    ModalCancellationSession::NotifyUnwind();
    return FAILED(hr)||ModalCancellationSession::Cancelled()?IDCANCEL:button;
}
}
