#pragma once
#include "../shell/parking.h"
#include "stage_snapshots.h"
#include <commctrl.h>
#include "../input/panel_gamepad.h"
#include "../input/gesture_protocol.h"
#include "../app/text.h"
#include "../motion.h"
#include "../render/corner_profile.h"
#include "../app/material_config.h"
#include "../render/render_host.h"
#include <array>
#include "../app/relay_timer_set.h"

namespace touchtoys::ui {
class StageWindow {
    HWND window_{}, list_{}, parkButton_{};
    int gestureToken_{}, edge_{}, travel_{};
    UINT originDpi_{96};
    POINT target_{};
    touchtoys::render::RenderHost* host_{};
    touchtoys::app::MaterialKind material_{touchtoys::app::MaterialKind::Mica};
    std::optional<touchtoys::render::GlassStyle> glass_;
    HMONITOR surfaceMonitor_{};
    float progress_{1}, velocity_{}, final_{1};
    ULONGLONG lastTick_{};

    void ApplyMaterial() {
        if (!window_ || !host_) return;
        host_->Detach(window_);
        DWM_SYSTEMBACKDROP_TYPE type = DWMSBT_NONE;
        using touchtoys::app::MaterialKind;
        if (material_==MaterialKind::Mica) type=DWMSBT_MAINWINDOW;
        if (material_==MaterialKind::Acrylic) type=DWMSBT_TRANSIENTWINDOW;
        DwmSetWindowAttribute(window_,DWMWA_SYSTEMBACKDROP_TYPE,&type,sizeof(type));
        surfaceMonitor_=MonitorFromWindow(window_,MONITOR_DEFAULTTONEAREST);
        if (glass_) host_->Attach(window_,*glass_);
        RedrawWindow(window_,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
    }

    void Shape() {
        RECT r{};
        if (!GetWindowRect(window_,&r)) return;
        int w=r.right-r.left, h=r.bottom-r.top;
        if (w<2 || h<2) return;
        auto curve=atrium::CornerFor(float(w),float(h),float(MulDiv(12,originDpi_,96)));
        HRGN bounds=CreateRectRgn(0,0,w,h);
        if (!bounds) return;
        for (int y=0;y<std::min(h/2,int(std::ceil(curve.reach)));++y) {
            int inset=0;
            while (inset<w/2 && atrium::CornerCoverage(inset+.5f,y+.5f,float(w),float(h),curve)<.5f) ++inset;
            if (!inset) continue;
            for (int row : {y,h-1-y}) {
                for (int left : {0,w-inset}) {
                    HRGN strip=CreateRectRgn(left,row,left+inset,row+1);
                    if (strip) { CombineRgn(bounds,bounds,strip,RGN_DIFF); DeleteObject(strip); }
                }
            }
        }
        if (!SetWindowRgn(window_,bounds,TRUE)) DeleteObject(bounds);
    }

    void Settle(float target, double swipeVelocity = 0) {
        gestureToken_=0;
        timers_.Stop(2);
        final_=target;
        velocity_=float(std::clamp(swipeVelocity*1000*originDpi_/96.0/std::max(1,travel_),-8.0,8.0));
        BOOL animate=TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animate,0);
        lastTick_=GetTickCount64();
        if (animate && timers_.Arm(window_,3,16)) return;
        Position(target);
        if (!target) DestroyWindow(window_);
    }

    void TickMotion() {
        auto now=GetTickCount64();
        float dt=std::min(0.12f,float(now-lastTick_)/1000.f);
        lastTick_=now;
        atrium::motion::kSmooth.Step(progress_,velocity_,final_,dt);
        bool finished=atrium::motion::Spring::AtRest(progress_,velocity_,final_);
        Position(finished ? final_ : progress_);
        if (finished) {
            timers_.Stop(3);
            if (!final_) DestroyWindow(window_);
        }
    }

    void Position(double progress) {
        progress_=float(progress);
        int delta = static_cast<int>(std::lround(travel_*(1-progress)));
        int x = target_.x, y = target_.y;
        if (edge_ == 0) x -= delta;
        else if (edge_ == 3) x += delta;
        else if (edge_ == 2) y += delta;
        else y -= delta;
        SetWindowPos(window_, nullptr, x, y, 0, 0, SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE);
    }
    HTHUMBNAIL thumbnail_{};
    bool thumbnailFault_{},sealed_{},windowFault_{};
    app::WindowTimerSet<1,3,0x570000> timers_;
    void DestroyView()noexcept{if(window_&&!DestroyWindow(window_))windowFault_=true;}
    StageSnapshots snapshots_;
    std::vector<shell::Task> tasks_;

    input::PanelGamepad gamepad_;
    bool eventGamepad_{};
    bool touchDown_{};
    bool touchMoved_{};
    POINT touchStart_{};
    int touchRow_{-1};

    void ApplyNavigation(input::Nav action) {
        using input::Nav;
        if (action==Nav::Close) { DestroyWindow(window_); return; }
        if (action==Nav::Choose) { Choose(); return; }
        if (tasks_.empty() || (action!=Nav::Up && action!=Nav::Down)) return;
        int row=static_cast<int>(SendMessageW(list_,LB_GETCURSEL,0,0));
        int next=std::clamp(row+(action==Nav::Down ? 1:-1),0,static_cast<int>(tasks_.size())-1);
        SendMessageW(list_,LB_SETCURSEL,next,0);
        Layout();
    }

    static LRESULT CALLBACK ListProc(HWND list, UINT msg, WPARAM wp, LPARAM lp,
                                     UINT_PTR, DWORD_PTR context) {
        auto& self = *reinterpret_cast<StageWindow*>(context);
        POINT point{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
        if (msg == WM_LBUTTONDOWN) {
            auto extra = static_cast<ULONG_PTR>(GetMessageExtraInfo());
            self.touchDown_ = (extra & 0xffffff80u) == 0xff515780u;
            self.touchMoved_ = false;
            self.touchStart_ = point;
            auto hit = SendMessageW(list, LB_ITEMFROMPOINT, 0, lp);
            self.touchRow_ = HIWORD(hit) ? -1 : LOWORD(hit);
        }
        if (self.touchDown_ && (msg == WM_MOUSEMOVE || msg == WM_LBUTTONUP)) {
            int threshold = MulDiv(8, GetDpiForWindow(list), 96);
            if (abs(point.x-self.touchStart_.x)>threshold || abs(point.y-self.touchStart_.y)>threshold)
                self.touchMoved_ = true;
            if (msg == WM_LBUTTONUP) {
                auto hit = SendMessageW(list, LB_ITEMFROMPOINT, 0, lp);
                bool tap = !self.touchMoved_ && !HIWORD(hit) && LOWORD(hit)==self.touchRow_;
                self.touchDown_ = false;
                auto result = DefSubclassProc(list, msg, wp, lp);
                if (tap && static_cast<size_t>(self.touchRow_) < self.tasks_.size())
                    PostMessageW(self.window_, WM_APP+1, 0, 0);
                return result;
            }
        }
        if (msg == WM_CANCELMODE || msg == WM_CAPTURECHANGED) self.touchDown_ = false;
        return DefSubclassProc(list, msg, wp, lp);
    }

    void ClearPreview() {
        if(thumbnail_&&FAILED(DwmUnregisterThumbnail(thumbnail_)))thumbnailFault_=true;
        thumbnail_=nullptr;
    }
    void Layout() {
        RECT r{};
        GetClientRect(window_,&r);
        int split=r.bottom/3;
        int footer = MulDiv(36, GetDpiForWindow(window_), 96);
        MoveWindow(list_,0,split,r.right,std::max(0L,r.bottom-split-footer),TRUE);
        MoveWindow(parkButton_,0,r.bottom-footer,r.right,footer,TRUE);
        ClearPreview();
        auto row=SendMessageW(list_,LB_GETCURSEL,0,0);
        if (row==LB_ERR || static_cast<size_t>(row)>=tasks_.size()) return;
        auto& source=tasks_[row].front();
        snapshots_.RequestImage(window_,source);
        InvalidateRect(window_,nullptr,TRUE);
        if (IsIconic(source.hwnd) || !source.Alive() || FAILED(DwmRegisterThumbnail(window_,source.hwnd,&thumbnail_))) return;
        SIZE size{};
        if (FAILED(DwmQueryThumbnailSourceSize(thumbnail_,&size)) || size.cx<=0 || size.cy<=0) return;
        double scale=std::min(double(r.right)/size.cx,double(split)/size.cy);
        LONG w=LONG(size.cx*scale), h=LONG(size.cy*scale);
        DWM_THUMBNAIL_PROPERTIES p{};
        p.dwFlags=DWM_TNP_VISIBLE|DWM_TNP_RECTDESTINATION;
        p.fVisible=TRUE;
        p.rcDestination={(r.right-w)/2,(split-h)/2,(r.right+w)/2,(split+h)/2};
        DwmUpdateThumbnailProperties(thumbnail_,&p);
    }
    void Choose() {
        auto row=SendMessageW(list_,LB_GETCURSEL,0,0);
        if (row==LB_ERR || static_cast<size_t>(row)>=tasks_.size()) return;
        auto selected=tasks_[row];
        DestroyWindow(window_);
        for (const auto& tile:selected) if (tile.Alive()) shell::RestoreParked(tile.hwnd);
        shell::ActivateTask(selected);
    }
    static LRESULT CALLBACK Proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
        auto* self=reinterpret_cast<StageWindow*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if (msg==WM_NCCREATE) {
            self=static_cast<StageWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
            self->window_=hwnd;
        }
        if (!self) return DefWindowProcW(hwnd,msg,wp,lp);
        if(msg==WM_TIMER){wp=self->timers_.Resolve(hwnd,wp);if(!wp)return 0;}
        if(self->sealed_&&msg!=WM_DESTROY&&msg!=WM_NCDESTROY)return DefWindowProcW(hwnd,msg,wp,lp);
        switch (msg) {
        case WM_CREATE:
            self->list_=CreateWindowExW(0,L"LISTBOX",nullptr,WS_CHILD|WS_VISIBLE|WS_VSCROLL|
                LBS_NOTIFY|LBS_NOINTEGRALHEIGHT|LBS_WANTKEYBOARDINPUT,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
            if (!self->list_ || !SetWindowSubclass(self->list_, ListProc, 1,
                reinterpret_cast<DWORD_PTR>(self))) return -1;
            self->parkButton_=CreateWindowW(L"BUTTON",touchtoys::app::Tr(L"停放选中任务"),WS_CHILD|WS_VISIBLE|WS_TABSTOP,
                0,0,1,1,hwnd,nullptr,nullptr,nullptr);
            if (!self->parkButton_) return -1;
            self->gamepad_ = {};
            if(!self->eventGamepad_)self->timers_.Arm(hwnd,1,50);
            SendMessageW(self->list_,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),FALSE);
            for (auto& task:self->tasks_) {
                auto label=task.front().title;
                if (task.size()>1) label+=L"  ("+std::to_wstring(task.size())+L")";
                SendMessageW(self->list_,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            }
            SendMessageW(self->list_,LB_SETCURSEL,0,0);
            return 0;
        case WM_APP+20:
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc=BeginPaint(hwnd,&ps);
            RECT area{};
            GetClientRect(hwnd,&area);
            area.bottom/=3;
            FillRect(dc,&area,GetSysColorBrush(COLOR_WINDOW));
            auto row=SendMessageW(self->list_,LB_GETCURSEL,0,0);
            if (!self->thumbnail_ && row!=LB_ERR && static_cast<size_t>(row)<self->tasks_.size())
                self->snapshots_.Draw(dc,area,self->tasks_[row].front());
            EndPaint(hwnd,&ps);
            return 0;
        }
        case WM_TIMER:
            if (wp == 3) { self->TickMotion(); return 0; }
            if (wp == 1&&!self->eventGamepad_) self->ApplyNavigation(self->gamepad_.Read(hwnd));
            if (wp == 2 && self->gestureToken_) DestroyWindow(hwnd);
            return 0;
        case WM_SIZE:
            if (self->list_) { self->Layout(); self->Shape(); }
            return 0;
        case WM_DPICHANGED: {
            self->originDpi_=HIWORD(wp);
            RECT r=*reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);
            return 0;
        }
        case WM_DESTROY:
            self->timers_.StopAll();
            self->ClearPreview();
            if (self->host_) self->host_->Detach(hwnd);
            return 0;
        case WM_VKEYTOITEM:
            if (LOWORD(wp)==VK_RETURN) { PostMessageW(hwnd,WM_APP+1,0,0); return -2; }
            if (LOWORD(wp)==VK_ESCAPE) { PostMessageW(hwnd,WM_CLOSE,0,0); return -2; }
            return -1;
        case WM_COMMAND:
            if (reinterpret_cast<HWND>(lp)==self->parkButton_ && HIWORD(wp)==BN_CLICKED) {
                auto row=SendMessageW(self->list_,LB_GETCURSEL,0,0);
                if (row!=LB_ERR && static_cast<size_t>(row)<self->tasks_.size()) {
                    if (shell::ParkTask(self->tasks_[row])) DestroyWindow(hwnd);
                    else SetWindowTextW(hwnd,touchtoys::app::Tr(L"无法停放选中任务"));
                }
                return 0;
            }
            if (HIWORD(wp)==LBN_SELCHANGE) self->Layout();
            if (HIWORD(wp)==LBN_DBLCLK) self->Choose();
            return 0;
        case WM_APP+1: self->Choose(); return 0;
        case WM_ACTIVATE:
            if(self->navigationFocusChanged)self->navigationFocusChanged();
            if (LOWORD(wp)==WA_INACTIVE) PostMessageW(hwnd,WM_CLOSE,0,0);
            break;
        case WM_NCDESTROY:
            self->timers_.StopAll();
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
            self->snapshots_.Hide();
            self->gestureToken_ = 0;
            self->ClearPreview();
            self->window_=self->list_=self->parkButton_=nullptr;
            self->tasks_.clear();
            if(self->visibilityChanged) self->visibilityChanged(false);
            break;
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
public:
    std::function<void(bool)> visibilityChanged;
    std::function<void()> navigationFocusChanged;
    void UseEventGamepad(bool value)noexcept{eventGamepad_=value;}
    HWND NavigationWindow()const noexcept{return eventGamepad_&&window_&&!gestureToken_&&GetForegroundWindow()==window_?window_:nullptr;}
    void Navigate(input::Nav action){if(NavigationWindow())ApplyNavigation(action);}
    bool IsOpen() const noexcept {return window_!=nullptr;}
    void Close(){DestroyView();}
    bool StopWindow()noexcept{sealed_=true;DestroyView();if(!window_)tasks_.clear();return !windowFault_&&!window_&&!list_&&!parkButton_&&!gestureToken_&&timers_.Confirmed();}
    bool ThumbnailsStopped()const noexcept{return !thumbnailFault_&&!thumbnail_&&!window_;}
    bool SnapshotsAttempted()const noexcept{return snapshots_.Attempted();}
    void BeginStopSnapshots(DWORD budget)noexcept{snapshots_.BeginStop(budget);}
    bool StopSnapshots(DWORD budget,HANDLE owner=nullptr)noexcept{return snapshots_.Stop(budget,owner);}
    ~StageWindow(){visibilityChanged={};navigationFocusChanged={};StopWindow();if(window_)SetWindowLongPtrW(window_,GWLP_USERDATA,0);}
    void RefreshLanguage() {
        if (!window_) return;
        SetWindowTextW(window_,touchtoys::app::Tr(L"台前调度"));
        SetWindowTextW(parkButton_,touchtoys::app::Tr(L"停放选中任务"));
    }
    void Configure(touchtoys::render::RenderHost& host, touchtoys::app::MaterialKind kind,
                   const touchtoys::render::GlassStyle& custom) {
        auto glass=touchtoys::app::ResolveMaterial(kind,custom);
        if (host_==&host && material_==kind && glass_==glass) return;
        host_=&host;
        material_=kind;
        glass_=glass;
        ApplyMaterial();
    }
    bool HandleRenderFailure(HWND failed) {
        if (failed!=window_) return false;
        if (MonitorFromWindow(failed,MONITOR_DEFAULTTONEAREST)!=surfaceMonitor_) ApplyMaterial();
        else RedrawWindow(failed,nullptr,nullptr,RDW_ERASE|RDW_INVALIDATE|RDW_ALLCHILDREN);
        return true;
    }

    using GesturePacket = touchtoys::input::GesturePacket;
    bool Gesture(const GesturePacket& p) {
        if (sealed_||windowFault_||p.token <= 0 || p.edge < 0 || p.edge > 4 || !std::isfinite(p.distance) ||
            !std::isfinite(p.velocity)) return false;
        if (p.phase == 0) {
            if (window_) return false;
            POINT origin{p.x,p.y};
            gestureToken_ = p.token;
            Open(&origin, p.edge,true);
            if (!window_) { gestureToken_=0; return false; }
            timers_.Arm(window_,2,10000);
            return true;
        }
        if (!window_ || p.token != gestureToken_) return false;
        if (p.phase == 3) { Settle(0); return true; }
        if (p.phase != 1 && p.phase != 2) return false;
        double progress=std::clamp(p.distance*originDpi_/96.0/std::max(1,travel_),0.0,1.0);
        if (p.phase == 1) {
            Position(progress);
            timers_.Arm(window_,2,10000);
        } else if (p.velocity > .55 || (p.velocity > -.55 && progress >= .35)) {
            Position(progress);
            Settle(1,p.velocity);
            SetForegroundWindow(window_);
            SetFocus(list_);
        } else { Position(progress); Settle(0,p.velocity); }
        return true;
    }
    void Open(const POINT* origin=nullptr, int edge=0, bool preview=false) {
        if(sealed_||windowFault_)return;
        if (window_) {if(!preview && gestureToken_) Settle(1);SetForegroundWindow(window_); return; }
        tasks_=shell::ReadTasks();
        HINSTANCE instance=GetModuleHandleW(nullptr);
        WNDCLASSW wc{};
        wc.hInstance=instance; wc.lpfnWndProc=Proc; wc.lpszClassName=L"TouchToys.Native.Stage";
        wc.hbrBackground=GetSysColorBrush(COLOR_WINDOW); wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        if (!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return;
        POINT pt{}; if (origin) pt=*origin; else GetCursorPos(&pt);
        auto monitor=MonitorFromPoint(pt,MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(mi)};
        if (!GetMonitorInfoW(monitor,&mi)) return;
        UINT dx=96,dy=96; GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&dx,&dy);
        const auto r=mi.rcWork;
        int width=std::min<int>(r.right-r.left,MulDiv(266,dx,96));
        int height=r.bottom-r.top;
        target_={r.left,r.top};
        edge_=edge; originDpi_=dx;
        if (edge==3) target_.x=r.right-width;
        if (edge!=0 && edge!=3) {
            width=r.right-r.left;
            height=std::min<int>(height,MulDiv(320,dy,96));
            if (edge==2) target_.y=r.bottom-height;
        }
        travel_=edge==0 || edge==3 ? width : height;
        HWND h=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,touchtoys::app::Tr(L"台前调度"),
            WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN,target_.x,target_.y,width,height,
            nullptr,nullptr,instance,this);
        if (!h) return;
        ApplyMaterial();
        if(visibilityChanged) visibilityChanged(true);
        if (preview) {
            Position(0);
            ShowWindow(h,SW_SHOWNOACTIVATE);
            return;
        }
        Position(0);
        ShowWindow(h,SW_SHOW);
        Settle(1);
        SetForegroundWindow(h);
        SetFocus(list_);
    }
};
}