#pragma once
#include "../app/text.h"
#include "../app/launcher_edit.h"
#include "../input/desktop_gate.h"
#include <shobjidl.h>
#include "../app/modal_cancellation.h"
#include <commctrl.h>
namespace touchtoys::ui {
struct LauncherPropertiesDialog {
    const app::CenterLauncher* existing{};
    uint32_t index{};
    HWND name{},path{},glyph{},keys{},error{};
    std::optional<app::LauncherEdit> result;
    bool Shortcut()const noexcept{return !existing||existing->action.kind==input::CustomKind::Shortcut;}
    static std::wstring Read(HWND control){
        int n=GetWindowTextLengthW(control);
        if(n<0||n>32767)return {};
        std::wstring s(size_t(n)+1,L'\0');
        auto len=GetWindowTextW(control,s.data(),n+1);s.resize(size_t(len));return s;
    }
    bool Save(){
        if(!input::DesktopGate{}.CanInteract())return false;
        app::LauncherEdit edit{};
        edit.kind=existing?app::LauncherEditKind::Properties:app::LauncherEditKind::AddShortcut;
        edit.index=index;edit.name=Read(name);
        auto icon=Read(path),symbol=Read(glyph);
        if(!app::LauncherPropertyText(edit.name,256,false)||!app::LauncherPropertyText(icon,32767,true)||!app::LauncherPropertyText(symbol,8,true)){
            SetWindowTextW(error,touchtoys::app::Tr(L"\u8bf7\u8f93\u5165\u6709\u6548\u7684\u540d\u79f0\u548c\u56fe\u6807\u503c\u3002"));return false;
        }
        if(!existing||icon!=existing->iconPath)edit.iconPath=icon;
        if(!existing||symbol!=existing->iconGlyph)edit.iconGlyph=symbol;
        if(Shortcut()){
            auto chord=Read(keys);
            if(!existing||chord!=app::FormatLauncherChord(existing->action.keys)){
                edit.keys=app::ParseLauncherChord(chord);
                if(!edit.keys){SetWindowTextW(error,touchtoys::app::Tr(L"\u65e0\u6548\u7684\u7ec4\u5408\u952e\uff0c\u4f8b\u5982 Ctrl + Shift + S"));return false;}
            }
        }
        result=std::move(edit);return true;
    }
};
inline void BrowseLauncherIcon(HWND hwnd,LauncherPropertiesDialog& d){
    try{
        winrt::com_ptr<IFileOpenDialog> dialog;
        if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(dialog.put()))))return;
        FILEOPENDIALOGOPTIONS flags{};
        if(FAILED(dialog->GetOptions(&flags))||FAILED(dialog->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR|FOS_NODEREFERENCELINKS)))return;
        const COMDLG_FILTERSPEC types[]{{touchtoys::app::Tr(L"\u652f\u6301\u7684\u56fe\u6807"),L"*.ico;*.png;*.jpg;*.jpeg;*.bmp;*.exe;*.dll;*.lnk"}};
        if(FAILED(dialog->SetFileTypes(1,types))||FAILED(app::ShowCancelableFileDialog(dialog.get(),hwnd)))return;
        winrt::com_ptr<IShellItem> item;
        if(FAILED(dialog->GetResult(item.put())))return;
        PWSTR raw{};
        if(FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&raw))||!raw)return;
        struct Free{PWSTR p;~Free(){CoTaskMemFree(p);}} free{raw};
        if(input::DesktopGate{}.CanInteract())SetWindowTextW(d.path,raw);
    }catch(...){}
}
inline INT_PTR CALLBACK LauncherPropertiesProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    auto* d=reinterpret_cast<LauncherPropertiesDialog*>(GetWindowLongPtrW(hwnd,DWLP_USER));
    if(msg==WM_INITDIALOG){
        d=reinterpret_cast<LauncherPropertiesDialog*>(lp);
        SetWindowLongPtrW(hwnd,DWLP_USER,reinterpret_cast<LONG_PTR>(d));
        SetWindowTextW(hwnd,d->existing?touchtoys::app::Tr(L"TouchToys - \u5feb\u6377\u9879\u5c5e\u6027"):touchtoys::app::Tr(L"TouchToys - \u6dfb\u52a0\u952e\u76d8\u5feb\u6377\u952e"));
        RECT client{};GetClientRect(hwnd,&client);
        auto control=[&](const wchar_t* cls,const wchar_t* text,DWORD style,int id,int x,int y,int w,int h){
            RECT r{x,y,x+w,y+h};MapDialogRect(hwnd,&r);
            auto child=CreateWindowW(cls,text,WS_VISIBLE|WS_CHILD|style,r.left,r.top,r.right-r.left,r.bottom-r.top,hwnd,reinterpret_cast<HMENU>(INT_PTR(id)),nullptr,nullptr);
            if(child)SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
            return child;
        };
        const auto* e=d->existing;
        control(L"STATIC",touchtoys::app::Tr(L"\u540d\u79f0"),0,201,8,8,180,12);
        d->name=control(L"EDIT",e?e->name.c_str():L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,101,8,22,260,14);
        control(L"STATIC",touchtoys::app::Tr(L"\u56fe\u6807\u6587\u4ef6\uff08\u7559\u7a7a\u4e3a\u81ea\u52a8\uff09"),0,202,8,42,240,12);
        d->path=control(L"EDIT",e?e->iconPath.c_str():L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,102,8,56,208,14);
        control(L"BUTTON",touchtoys::app::Tr(L"\u6d4f\u89c8\u2026"),WS_TABSTOP,105,220,56,48,14);
        control(L"STATIC",touchtoys::app::Tr(L"\u5907\u7528\u5b57\u5f62\uff08\u53ef\u9009\uff09"),0,203,8,76,240,12);
        d->glyph=control(L"EDIT",e?e->iconGlyph.c_str():L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,103,8,90,260,14);
        if(d->Shortcut()){
            control(L"STATIC",touchtoys::app::Tr(L"\u6309\u952e\uff08\u5982 Ctrl + Shift + S\u3001F1\u30010x25\uff09"),0,204,8,110,260,12);
            auto text=e?app::FormatLauncherChord(e->action.keys):std::wstring{};
            d->keys=control(L"EDIT",text.c_str(),WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,104,8,124,260,14);
        }
        d->error=control(L"STATIC",L"",0,205,8,144,260,24);
        control(L"BUTTON",touchtoys::app::Tr(L"\u4fdd\u5b58"),WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK,165,173,49,16);
        control(L"BUTTON",touchtoys::app::Tr(L"\u53d6\u6d88"),WS_TABSTOP,IDCANCEL,219,173,49,16);
        if(!d->name||!d->path||!d->glyph||!d->error||(d->Shortcut()&&!d->keys)){EndDialog(hwnd,IDCANCEL);return TRUE;}
        SendMessageW(d->name,EM_SETLIMITTEXT,256,0);
        SendMessageW(d->path,EM_SETLIMITTEXT,32767,0);
        SendMessageW(d->glyph,EM_SETLIMITTEXT,8,0);
        if(d->keys)SendMessageW(d->keys,EM_SETLIMITTEXT,512,0);
        return TRUE;
    }
    if(!d)return FALSE;
    if(msg==WM_COMMAND){
        switch(LOWORD(wp)){
        case 105:BrowseLauncherIcon(hwnd,*d);return TRUE;
        case IDOK:if(d->Save())EndDialog(hwnd,IDOK);return TRUE;
        case IDCANCEL:EndDialog(hwnd,IDCANCEL);return TRUE;
        }
    }
    if(msg==WM_CLOSE){EndDialog(hwnd,IDCANCEL);return TRUE;}
    return FALSE;
}
inline std::optional<app::LauncherEdit> PickLauncherProperties(HWND owner,const app::CenterLauncher* existing=nullptr,uint32_t index=0){
    if(app::ModalCancellationSession::Cancelled())return {};
    LauncherPropertiesDialog state{};state.existing=existing;state.index=index;
    struct alignas(DWORD) Template{DLGTEMPLATE dialog;WORD menu{},windowClass{},title{};} form{};
    form.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;
    form.dialog.cx=276;form.dialog.cy=198;
    auto result=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&form.dialog,owner,LauncherPropertiesProc,reinterpret_cast<LPARAM>(&state));
    app::ModalCancellationSession::NotifyUnwind();
    return result==IDOK&&!app::ModalCancellationSession::Cancelled()?std::move(state.result):std::nullopt;
}
}