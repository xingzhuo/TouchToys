#pragma once
#include "../render/render_host.h"
#include "material_config.h"

namespace touchtoys::app {
// UI/render thread owns this object. Producers wake it with the frame event
// or a window message. No idle polling when no surfaces need rendering.
enum class LifecycleWake { OwnerExited, StopRequested };
struct LifecycleWait {
    HANDLE owner{},stop{};
    std::function<int(LifecycleWake)> onExit;
};
class RenderLoop {
    struct Event {
        HANDLE handle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        Event() { if (!handle) winrt::throw_last_error(); }
        bool Close()noexcept{if(!handle)return true;if(!CloseHandle(handle))return false;handle=nullptr;return true;}
        ~Event() { Close(); }
        Event(const Event&) = delete;
        Event& operator=(const Event&) = delete;
    } frame_;
    render::RenderHost host_{frame_.handle};
    bool terminalWake_{},wakeFault_{};
public:
    render::RenderHost& Host() noexcept { return host_; }
    void Wake() noexcept { if(!terminalWake_&&!SetEvent(frame_.handle))wakeFault_=true; }
    // No capture or UI surface may retain the borrowed wake handle at close.
    bool ReleaseTerminalWake(AsyncDrain& drain)noexcept{
        if(!host_.TerminalQuiescent()||drain.Status()!=DrainStatus::Drained)return false;
        terminalWake_=true;
        const bool drained=drain.ReleaseEvent();
        if(!frame_.Close())wakeFault_=true;
        return drained&&!wakeFault_;
    }
    int Run(const std::function<void(HWND)>& fallback, HANDLE reloadEvent, const std::function<void()>& reload,
            const LifecycleWait& lifecycle={}) {
        if(terminalWake_||wakeFault_)return 1;
        if((lifecycle.owner||lifecycle.stop)&&(!lifecycle.owner||!lifecycle.stop||!lifecycle.onExit))return 1;
        HANDLE events[4]{};DWORD count=0,refresh=MAXDWORD;
        if(lifecycle.owner){events[count++]=lifecycle.owner;events[count++]=lifecycle.stop;}
        if(reloadEvent){refresh=count;events[count++]=reloadEvent;}
        events[count++]=frame_.handle;
        for(DWORD i=0;i<count;++i)for(DWORD j=0;j<i;++j)if(events[i]==events[j])return 1;
        auto exitWake=[&]()->std::optional<int>{
            if(!lifecycle.owner)return {};
            const auto a=WaitForSingleObject(lifecycle.owner,0);
            if(a==WAIT_OBJECT_0)return lifecycle.onExit(LifecycleWake::OwnerExited);
            if(a!=WAIT_TIMEOUT)return 1;
            const auto b=WaitForSingleObject(lifecycle.stop,0);
            if(b==WAIT_OBJECT_0)return lifecycle.onExit(LifecycleWake::StopRequested);
            if(b!=WAIT_TIMEOUT)return 1;
            return {};
        };
        for (;;) {
            DWORD result = MsgWaitForMultipleObjectsEx(count, events,
                INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (result == WAIT_FAILED||result-WAIT_OBJECT_0>count) return 1;
            if(auto exit=exitWake())return *exit;
            if (refresh!=MAXDWORD && result == WAIT_OBJECT_0+refresh) reload();
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) return static_cast<int>(msg.wParam);
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
                if(auto exit=exitWake())return *exit;
            }
            if(auto exit=exitWake())return *exit;
            for (HWND hwnd : host_.Render()) {
                host_.Detach(hwnd);
                if (fallback) fallback(hwnd);
            }
        }
    }
};
} // namespace touchtoys::app
