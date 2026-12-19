#pragma once
#include <functional>
#include "../shell/stage_tasks.h"
#include "../input/panel_gamepad.h"
#include "../app/text.h"
#include <windowsx.h>
#include "../app/relay_timer_set.h"

namespace touchtoys::ui {
class OverviewWindow {
    HWND window_{};
    std::vector<shell::Task> tasks_;
    struct Card { size_t index; RECT bounds; HTHUMBNAIL thumbnail; };
    std::vector<Card> cards_;
    bool thumbnailFault_{},sealed_{},windowFault_{};
    app::WindowTimerSet<1,3,0x580000> timers_;
    void DestroyView()noexcept{if(window_&&!DestroyWindow(window_))windowFault_=true;}
    input::PanelGamepad gamepad_;
    bool eventGamepad_{};
    int selected_{}, scroll_{}, maxScroll_{}, stride_{};
    UINT dpi_{96}, pointer_{};
    int token_{};
    RECT screen_{};
    void Reveal(double value) {
        double progress=std::clamp(value,0.0,1.0);
        int y=screen_.top+static_cast<int>((1-progress)*(screen_.bottom-screen_.top)*.65);
        SetWindowPos(window_,nullptr,screen_.left,y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    bool tracking_{};
    int pressed_{-1}, startScroll_{}, closingIndex_{-1};
    POINT start_{};
    int Dip(int value) const { return MulDiv(value,dpi_,96); }

    void ClearCards() {
        for (auto& card:cards_) if(card.thumbnail&&FAILED(DwmUnregisterThumbnail(card.thumbnail)))thumbnailFault_=true;
        cards_.clear();
    }
    void Layout() {
        RECT client{};
        GetClientRect(window_,&client);
        int width=client.right,height=client.bottom;
        if (width<=0 || height<=0) return;
        int gap=Dip(16);
        int cw=std::max(1,std::min(Dip(300),width-2*gap));
        int ch=std::max(1,std::min(Dip(220),(height-4*gap)/2));
        stride_=cw+gap;
        int count=(static_cast<int>(tasks_.size())+1)/2;
        maxScroll_=std::max(0,gap+count*stride_-width);
        scroll_=std::clamp(scroll_,0,maxScroll_);
        int left=std::max(gap,(width-count*stride_+gap)/2)-scroll_;
        int top=(height-ch*2-gap)/2;
        auto old=std::move(cards_); cards_.clear();
        for (size_t i=0;i<tasks_.size();++i) {
            int x=left+static_cast<int>(i/2)*stride_,y=top+static_cast<int>(i%2)*(ch+gap);
            if (x+cw<=0 || x>=width) continue;
            Card card{i,{x,y,x+cw,y+ch},nullptr};
            auto found=std::find_if(old.begin(),old.end(),[i](auto& item){return item.index==i;});
            if (found!=old.end()) card.thumbnail=std::exchange(found->thumbnail,nullptr);
            const auto& tile=tasks_[i].front();
            if (!card.thumbnail && tile.Alive()) DwmRegisterThumbnail(window_,tile.hwnd,&card.thumbnail);
            if (card.thumbnail) {
                SIZE src{};
                if (SUCCEEDED(DwmQueryThumbnailSourceSize(card.thumbnail,&src)) && src.cx>0 && src.cy>0) {
                    int ph=std::max(1,ch-Dip(32));
                    double ratio=std::min(double(cw)/src.cx,double(ph)/src.cy);
                    int w=int(src.cx*ratio),h=int(src.cy*ratio);
                    int px=x+(cw-w)/2,py=y+(ph-h)/2;
                    DWM_THUMBNAIL_PROPERTIES p{};
                    p.dwFlags=DWM_TNP_RECTDESTINATION|DWM_TNP_VISIBLE;
                    p.fVisible=TRUE;
                    p.rcDestination={px,py,px+w,py+h};
                    DwmUpdateThumbnailProperties(card.thumbnail,&p);
                }
            }
            cards_.push_back(card);
        }
        for (auto& card:old) if(card.thumbnail&&FAILED(DwmUnregisterThumbnail(card.thumbnail)))thumbnailFault_=true;
        InvalidateRect(window_,nullptr,FALSE);
    }
    int Hit(POINT pt) const {
        for (auto& card:cards_) if (PtInRect(&card.bounds,pt)) return static_cast<int>(card.index);
        return -1;
    }
    void Activate(int index) {
        if (index<0 || index>=static_cast<int>(tasks_.size())) return;
        auto tile=tasks_[index].front();
        DestroyWindow(window_);
        if (tile.Alive()) {
            if (IsIconic(tile.hwnd)) ShowWindowAsync(tile.hwnd,SW_RESTORE);
            SetForegroundWindow(tile.hwnd);
        }
    }
    void Nav(input::Nav nav) {
        using input::Nav;
        if (nav==Nav::Close) { DestroyWindow(window_); return; }
        if (tasks_.empty() || nav==Nav::None) return;
        if (nav==Nav::Choose) { Activate(selected_); return; }
        int next=selected_;
        if (nav==Nav::Up && next%2) --next;
        if (nav==Nav::Down && next%2==0) ++next;
        if (nav==Nav::Left) next-=2;
        if (nav==Nav::Right) next+=2;
        if (next<0 || next>=static_cast<int>(tasks_.size())) return;
        selected_=next;
        RECT r{}; GetClientRect(window_,&r);
        int left=Dip(16)+(next/2)*stride_,right=left+stride_;
        if (left<scroll_) scroll_=left-Dip(16);
        if (right>scroll_+r.right) scroll_=right-r.right;
        Layout();
    }
    void Press(POINT pt) {
        tracking_=true; start_=pt; pressed_=Hit(pt); startScroll_=scroll_;
        if (pressed_>=0) selected_=pressed_;
        InvalidateRect(window_,nullptr,FALSE);
    }
    void Move(POINT pt) {
        if (!tracking_) return;
        int dx=pt.x-start_.x,dy=pt.y-start_.y;
        if (abs(dx)>abs(dy) && abs(dx)>Dip(5)) { scroll_=startScroll_-dx; Layout(); }
    }
    void Release(POINT pt) {
        if (!tracking_) return;
        tracking_=false;
        int dx=pt.x-start_.x,dy=pt.y-start_.y;
        if (std::max(abs(dx),abs(dy))<Dip(8)) {
            if (pressed_>=0 && pressed_==Hit(pt)) Activate(pressed_);
            else if (pressed_<0) DestroyWindow(window_);
            return;
        }
        if (abs(dx)>=abs(dy)) return;
        if (pressed_<0 && dy>Dip(48)) { DestroyWindow(window_); return; }
        if (dy>=-Dip(72)) return;
        if (pressed_<0) {
            DestroyWindow(window_);
            INPUT keys[2]{};
            keys[0].type=keys[1].type=INPUT_KEYBOARD;
            keys[0].ki.wVk=keys[1].ki.wVk=VK_LWIN;
            keys[1].ki.dwFlags=KEYEVENTF_KEYUP;
            SendInput(2,keys,sizeof(INPUT));
        } else {
            auto& tile=tasks_[pressed_].front();
            if (tile.Alive() && PostMessageW(tile.hwnd,WM_CLOSE,0,0)) {
                closingIndex_=pressed_;
                timers_.Arm(window_,2,350);
            }
        }
    }
    static LRESULT CALLBACK Proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
        auto* self=reinterpret_cast<OverviewWindow*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if (msg==WM_NCCREATE) {
            self=static_cast<OverviewWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
            self->window_=hwnd;
        }
        if (!self) return DefWindowProcW(hwnd,msg,wp,lp);
        if(msg==WM_TIMER){wp=self->timers_.Resolve(hwnd,wp);if(!wp)return 0;}
        if(self->sealed_&&msg!=WM_DESTROY&&msg!=WM_NCDESTROY)return DefWindowProcW(hwnd,msg,wp,lp);
        POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        using input::Nav;
        switch (msg) {
        case WM_CREATE: if(!self->eventGamepad_)self->timers_.Arm(hwnd,1,50); return 0;
        case WM_SIZE: self->Layout(); return 0;
        case WM_KEYDOWN:
            switch (wp) {
            case VK_RETURN:self->Nav(Nav::Choose);break; case VK_ESCAPE:self->Nav(Nav::Close);break;
            case VK_UP:self->Nav(Nav::Up);break; case VK_DOWN:self->Nav(Nav::Down);break;
            case VK_LEFT:self->Nav(Nav::Left);break; case VK_RIGHT:self->Nav(Nav::Right);break;
            } return 0;
        case WM_MOUSEWHEEL:
            self->scroll_-=MulDiv(GET_WHEEL_DELTA_WPARAM(wp),self->Dip(80),WHEEL_DELTA);
            self->Layout(); return 0;
        case WM_POINTERDOWN: case WM_POINTERUPDATE: case WM_POINTERUP: {
            UINT id=GET_POINTERID_WPARAM(wp); POINTER_INFO info{};
            if (!GetPointerInfo(id,&info) || info.pointerType!=PT_TOUCH) break;
            pt=info.ptPixelLocation; ScreenToClient(hwnd,&pt);
            if (info.pointerFlags&POINTER_FLAG_CANCELED) {
                if (self->pointer_==id) { self->tracking_=false; self->pointer_=0; } return 0;
            }
            if (msg==WM_POINTERDOWN && !self->pointer_) { self->pointer_=id; self->Press(pt); }
            else if (id==self->pointer_) {
                if (msg==WM_POINTERUP) { self->pointer_=0; self->Release(pt); }
                else self->Move(pt);
            }
            return 0;
        }
        case WM_POINTERCAPTURECHANGED:
            if (GET_POINTERID_WPARAM(wp)==self->pointer_) { self->pointer_=0; self->tracking_=false; }
            return 0;
        case WM_LBUTTONDOWN: self->Press(pt); SetCapture(hwnd); return 0;
        case WM_MOUSEMOVE: if (!self->pointer_) self->Move(pt); return 0;
        case WM_LBUTTONUP: self->Release(pt); if(GetCapture()==hwnd&&(!ReleaseCapture()||GetCapture()==hwnd))self->windowFault_=true; return 0;
        case WM_CAPTURECHANGED: self->tracking_=false; return 0;
        case WM_TIMER:
            if (wp==3 && self->token_) { DestroyWindow(hwnd); return 0; }
            if (wp==1&&!self->eventGamepad_) self->Nav(self->gamepad_.Read(hwnd));
            if (wp==2 && self->closingIndex_>=0) {
                self->timers_.Stop(2);
                int index=std::exchange(self->closingIndex_,-1);
                if (self->tasks_[index].front().Alive()) self->Activate(index);
                else {
                    self->ClearCards();
                    self->tasks_.erase(self->tasks_.begin()+index);
                    self->selected_=std::max(0,std::min(self->selected_,static_cast<int>(self->tasks_.size())-1));
                    self->Layout();
                }
            } return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{}; HDC dc=BeginPaint(hwnd,&ps);
            FillRect(dc,&ps.rcPaint,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            SetBkMode(dc,TRANSPARENT); SetTextColor(dc,RGB(255,255,255));
            for (const auto& card:self->cards_) {
                RECT text=card.bounds; text.top=text.bottom-self->Dip(32);
                DrawTextW(dc,self->tasks_[card.index].front().title.c_str(),-1,&text,
                    DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
                if (self->selected_==static_cast<int>(card.index))
                    FrameRect(dc,&card.bounds,GetSysColorBrush(COLOR_HIGHLIGHT));
            }
            EndPaint(hwnd,&ps); return 0;
        }
        case WM_ACTIVATE: if(self->navigationFocusChanged)self->navigationFocusChanged(); if (LOWORD(wp)==WA_INACTIVE) PostMessageW(hwnd,WM_CLOSE,0,0); break;
        case WM_DESTROY:
            self->timers_.StopAll();
            if(GetCapture()==hwnd&&(!ReleaseCapture()||GetCapture()==hwnd))self->windowFault_=true;
            self->ClearCards();return 0;
        case WM_NCDESTROY:
            self->timers_.StopAll();SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
            self->ClearCards(); self->tasks_.clear(); self->window_=nullptr;
            self->tracking_=false; self->pointer_=0; self->closingIndex_=-1; self->token_=0;
            if(self->visibilityChanged) self->visibilityChanged(false);
            break;
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
public:
    std::function<void(bool)> visibilityChanged;
    std::function<void()> navigationFocusChanged;
    void UseEventGamepad(bool value)noexcept{eventGamepad_=value;}
    HWND NavigationWindow()const noexcept{return eventGamepad_&&window_&&!token_&&GetForegroundWindow()==window_?window_:nullptr;}
    void Navigate(input::Nav action){if(NavigationWindow())Nav(action);}
    bool IsOpen() const noexcept { return window_!=nullptr; }
    bool ThumbnailsStopped()const noexcept{return !thumbnailFault_&&cards_.empty()&&!window_;}
    void Close(){DestroyView();}
    bool StopWindow()noexcept{sealed_=true;DestroyView();if(!window_)tasks_.clear();return !windowFault_&&!window_&&!tracking_&&!pointer_&&!token_&&closingIndex_<0&&timers_.Confirmed();}
    ~OverviewWindow(){visibilityChanged={};navigationFocusChanged={};StopWindow();if(window_)SetWindowLongPtrW(window_,GWLP_USERDATA,0);}
    bool Gesture(int token,int phase,POINT origin,double progress) {
        if (sealed_||windowFault_||token<=0 || !std::isfinite(progress)) return false;
        if (phase==0) {
            if (window_ || !Open(origin,true)) return false;
            token_=token;
            timers_.Arm(window_,3,10000);
            return true;
        }
        if (!window_ || token_!=token) return false;
        if (phase==1) { Reveal(progress); timers_.Arm(window_,3,10000); return true; }
        if (phase==2) {
            timers_.Stop(3); token_=0; Reveal(1); SetForegroundWindow(window_); return true;
        }
        if (phase==3) { DestroyWindow(window_); return true; }
        return false;
    }
    bool Open(POINT pt,bool interactive=false) {
        if(sealed_||windowFault_)return false;
        if (window_) { SetForegroundWindow(window_); return true; }
        HINSTANCE instance=GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.hInstance=instance; wc.lpfnWndProc=Proc;
        wc.lpszClassName=L"TouchToys.Native.Overview"; wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        if (!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
        auto monitor=MonitorFromPoint(pt,MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(mi)}; if (!GetMonitorInfoW(monitor,&mi)) return false;
        UINT y=96; GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&dpi_,&y);
        scroll_=selected_=0; gamepad_={};
        tasks_=shell::ReadTasks(false);
        RECT r=screen_=mi.rcMonitor;
        HWND h=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,wc.lpszClassName,app::Tr(L"后台任务列表"),
            WS_POPUP,r.left,r.top,r.right-r.left,r.bottom-r.top,nullptr,nullptr,instance,this);
        if (!h) return false;
        if (interactive) { Reveal(0); ShowWindow(h,SW_SHOWNOACTIVATE); }
        else { ShowWindow(h,SW_SHOW); SetForegroundWindow(h); }
        if(visibilityChanged) visibilityChanged(true);
        return true;
    }
};
}