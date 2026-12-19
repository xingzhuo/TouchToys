#pragma once
#include "../app/modal_cancellation.h"
#include "../app/text.h"
#include "../app/installed_apps.h"
#include "../input/desktop_gate.h"
namespace touchtoys::ui {
struct InstalledDialog {
    std::shared_ptr<app::InstalledAppsJob> job=std::make_shared<app::InstalledAppsJob>();
    const app::CenterLaunchers& existing;
    app::WaitableJobThread& worker;
    std::optional<app::LauncherEdit> selected;
    std::vector<size_t> rows;
    HWND search{},list{},status{},add{},cancel{};
    uint64_t start=GetTickCount64();
    bool loaded{};
    explicit InstalledDialog(const app::CenterLaunchers& entries,app::WaitableJobThread& slot):existing(entries),worker(slot){}
    void Filter(){
        if(!loaded)return;
        wchar_t query[257]{};GetWindowTextW(search,query,257);
        rows.clear();SendMessageW(list,LB_RESETCONTENT,0,0);
        for(auto i:app::FilterInstalled(job->apps,query)){
            const auto& item=job->apps[i];
            if(std::any_of(existing.entries.begin(),existing.entries.end(),[&](const auto& e){return e.action.kind==input::CustomKind::Launch&&app::InstalledTargetEqual(e.action.target,item.target);}))continue;
            auto label=item.name+L"  ["+item.target+L"]";
            if(SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()))<0)break;
            rows.push_back(i);
        }
        auto text=std::to_wstring(rows.size())+L" "+touchtoys::app::Tr(L"\u53ef\u7528\u5e94\u7528");
        if(job->incomplete)text+=std::wstring(L" (")+touchtoys::app::Tr(L"\u90e8\u5206\u626b\u63cf\u7ed3\u679c")+L")";
        SetWindowTextW(status,text.c_str());EnableWindow(add,FALSE);
    }
    bool Pick(){
        if(!loaded||!input::DesktopGate{}.CanInteract())return false;
        auto row=SendMessageW(list,LB_GETCURSEL,0,0);
        if(row<0||size_t(row)>=rows.size())return false;
        const auto& item=job->apps[rows[size_t(row)]];
        selected=app::LauncherEdit{app::LauncherEditKind::Add,0,item.name,item.target};return true;
    }
};
inline void LayoutInstalled(HWND hwnd,InstalledDialog& d){
    RECT rect{};GetClientRect(hwnd,&rect);
    const int pad=12,w=(std::max)(1,int(rect.right)-2*pad),h=int(rect.bottom);
    MoveWindow(d.search,pad,pad,w,25,TRUE);
    MoveWindow(d.status,pad,44,w,22,TRUE);
    MoveWindow(d.list,pad,72,w,(std::max)(1,h-116),TRUE);
    MoveWindow(d.add,rect.right-188,h-34,80,26,TRUE);
    MoveWindow(d.cancel,rect.right-98,h-34,86,26,TRUE);
}
inline INT_PTR CALLBACK InstalledDialogProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    auto* d=reinterpret_cast<InstalledDialog*>(GetWindowLongPtrW(hwnd,DWLP_USER));
    if(msg==WM_INITDIALOG){
        d=reinterpret_cast<InstalledDialog*>(lp);SetWindowLongPtrW(hwnd,DWLP_USER,reinterpret_cast<LONG_PTR>(d));
        SetWindowTextW(hwnd,touchtoys::app::Tr(L"TouchToys - \u5df2\u5b89\u88c5\u5e94\u7528"));
        auto control=[&](const wchar_t* type,const wchar_t* label,DWORD style,int id){
            auto child=CreateWindowExW(0,type,label,WS_CHILD|WS_VISIBLE|style,0,0,1,1,hwnd,reinterpret_cast<HMENU>(INT_PTR(id)),nullptr,nullptr);
            if(child)SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
            return child;
        };
        d->search=control(L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,100);
        d->status=control(L"STATIC",touchtoys::app::Tr(L"\u6b63\u5728\u8bfb\u53d6\u5df2\u5b89\u88c5\u5e94\u7528\u2026"),0,101);
        d->list=control(L"LISTBOX",L"",WS_TABSTOP|WS_BORDER|WS_VSCROLL|WS_HSCROLL|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,102);
        d->add=control(L"BUTTON",touchtoys::app::Tr(L"\u6dfb\u52a0"),WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK);
        d->cancel=control(L"BUTTON",touchtoys::app::Tr(L"\u53d6\u6d88"),WS_TABSTOP,IDCANCEL);
        if(!d->search||!d->status||!d->list||!d->add||!d->cancel){EndDialog(hwnd,IDCANCEL);return TRUE;}
        SendMessageW(d->search,EM_SETLIMITTEXT,256,0);SendMessageW(d->search,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(touchtoys::app::Tr(L"\u6309\u540d\u79f0\u6216\u5e94\u7528\u6807\u8bc6\u7b26\u641c\u7d22")));
        EnableWindow(d->add,FALSE);LayoutInstalled(hwnd,*d);
        if(!SetTimer(hwnd,1,150,nullptr)){EndDialog(hwnd,IDCANCEL);return TRUE;}
        if(!app::StartInstalledApps(d->worker,d->job)){SetWindowTextW(d->status,touchtoys::app::Tr(L"\u53e6\u4e00\u9879\u5e94\u7528\u626b\u63cf\u4ecd\u5728\u8fd0\u884c\u3002"));d->loaded=true;}
        return TRUE;
    }
    if(!d)return FALSE;
    if(msg==WM_TIMER){
        if(app::ModalCancellationSession::Cancelled()||!input::DesktopGate{}.CanInteract()){EndDialog(hwnd,IDCANCEL);return TRUE;}
        if(!d->loaded&&d->job->Done()&&d->worker.Reap()){ 
            d->loaded=true;
            if(d->job->success)d->Filter();
            else SetWindowTextW(d->status,touchtoys::app::Tr(L"\u65e0\u6cd5\u8bfb\u53d6\u5df2\u5b89\u88c5\u5e94\u7528\u3002"));
        }else if(!d->loaded&&GetTickCount64()-d->start>15000){
            d->job->cancelled=true;d->loaded=true;SetWindowTextW(d->status,touchtoys::app::Tr(L"\u5e94\u7528\u626b\u63cf\u8d85\u65f6\uff0c\u8bf7\u5173\u95ed\u540e\u91cd\u8bd5\u3002"));
        }
        return TRUE;
    }
    if(msg==WM_SIZE){if(d->search)LayoutInstalled(hwnd,*d);return TRUE;}
    if(msg==WM_COMMAND){
        const auto id=LOWORD(wp),code=HIWORD(wp);
        if(id==IDCANCEL){EndDialog(hwnd,IDCANCEL);return TRUE;}
        if(id==100&&code==EN_CHANGE){if(d->job->Done()&&d->job->success&&!d->job->cancelled.load())d->Filter();return TRUE;}
        if(id==102&&code==LBN_SELCHANGE){EnableWindow(d->add,SendMessageW(d->list,LB_GETCURSEL,0,0)!=LB_ERR);return TRUE;}
        if(id==IDOK||(id==102&&code==LBN_DBLCLK)){if(d->Pick())EndDialog(hwnd,IDOK);return TRUE;}
    }
    if(msg==WM_CLOSE){EndDialog(hwnd,IDCANCEL);return TRUE;}
    if(msg==WM_DESTROY){KillTimer(hwnd,1);d->job->cancelled=true;return TRUE;}
    return FALSE;
}
inline std::optional<app::LauncherEdit> PickInstalledApp(HWND owner,const app::CenterLaunchers& existing,app::WaitableJobThread& worker){
    if(existing.incomplete||app::ModalCancellationSession::Cancelled())return {};
    InstalledDialog state(existing,worker);
    struct alignas(DWORD) Template{DLGTEMPLATE dialog;WORD menu{},windowClass{},title{};} form{};
    form.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;
    form.dialog.cx=310;form.dialog.cy=225;
    const auto result=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&form.dialog,owner,InstalledDialogProc,reinterpret_cast<LPARAM>(&state));
    state.job->cancelled=true;
    worker.Reap();
    app::ModalCancellationSession::NotifyUnwind();
    return result==IDOK&&!app::ModalCancellationSession::Cancelled()?std::move(state.selected):std::nullopt;
}
}