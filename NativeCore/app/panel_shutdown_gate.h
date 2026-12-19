#pragma once
#include <windows.h>
namespace touchtoys::app {
inline constexpr DWORD PanelShutdownBudgetMs=2000;
// Caller supplies the same start tick for all terminal producers; exhaustion
// still permits a zero-time observation of a signaled worker.
constexpr DWORD RemainingPanelShutdownBudget(ULONGLONG started,ULONGLONG now,DWORD budget=PanelShutdownBudgetMs)noexcept{
    return now>=started&&now-started<budget?static_cast<DWORD>(budget-(now-started)):0;
}
// UI-owner thread only. Terminal, never reopened by a delayed callback.
class PanelShutdownGate{
    enum class Phase{Open,Closing,Destroying,Destroyed};
    Phase phase_=Phase::Open;
    unsigned active_{};
    bool quitPending_{};
    void Leave()noexcept{if(--active_==0&&quitPending_){quitPending_=false;PostQuitMessage(0);}}
public:
    bool Open()const noexcept{return phase_==Phase::Open;}
    // Tracks modal continuations spanning reentrant message pumps.
    // No waiting here: the caller must not destroy the gate until scopes unwind.
    class Operation{
        PanelShutdownGate* owner_{};
    public:
        explicit Operation(PanelShutdownGate& gate)noexcept{
            if(gate.Open()){owner_=&gate;++gate.active_;}
        }
        Operation(const Operation&)=delete;
        Operation& operator=(const Operation&)=delete;
        ~Operation(){if(owner_)owner_->Leave();}
        explicit operator bool()const noexcept{return owner_&&owner_->Open();}
    };
    bool OperationsDrained()const noexcept{return active_==0;}
    // Terminal callers can close admission immediately while a nested modal
    // scope unwinds. Post WM_QUIT exactly when the last scope leaves.
    void QuitWhenDrained()noexcept{if(Open())return;if(active_)quitPending_=true;else PostQuitMessage(0);}
    bool Begin()noexcept{if(!Open())return false;phase_=Phase::Closing;return true;}
    bool EnterDestroy()noexcept{
        if(phase_==Phase::Destroying||phase_==Phase::Destroyed)return false;
        phase_=Phase::Destroying;return true;
    }
    void Finish()noexcept{phase_=Phase::Destroyed;}
    bool Finished()const noexcept{return phase_==Phase::Destroyed&&!active_&&!quitPending_;}
    bool Allows(UINT message)const noexcept{
        return Open()||message==WM_DESTROY||message==WM_NCDESTROY;
    }
};
// The terminal owner must not destroy another thread's window, even if a
// stale handle is reused. A surviving HWND is never positive release proof.
inline bool DestroyTerminalWindow(HWND hwnd)noexcept{
    if(!hwnd||!IsWindow(hwnd))return true;
    DWORD pid{};const auto thread=GetWindowThreadProcessId(hwnd,&pid);
    if(thread!=GetCurrentThreadId()||pid!=GetCurrentProcessId())return false;
    return DestroyWindow(hwnd)!=FALSE&&!IsWindow(hwnd);
}
}