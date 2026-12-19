#pragma once
#include "../app/text.h"
#include "../app/launcher_edit.h"
#include "launcher_properties_dialog.h"
#include <shobjidl.h>
#include "../app/modal_cancellation.h"
#include <commctrl.h>
#include <filesystem>
namespace touchtoys::ui {
inline std::optional<app::LauncherEdit> PickLauncherFile(HWND owner){
    try{
        winrt::com_ptr<IFileOpenDialog> dialog;
        if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(dialog.put()))))return {};
        FILEOPENDIALOGOPTIONS flags{};
        if(FAILED(dialog->GetOptions(&flags))||FAILED(dialog->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR|FOS_NODEREFERENCELINKS)))return {};
        const COMDLG_FILTERSPEC types[]{{touchtoys::app::Tr(L"\u5e94\u7528\u7a0b\u5e8f\u548c\u5feb\u6377\u65b9\u5f0f"),L"*.exe;*.lnk"}};
        if(FAILED(dialog->SetFileTypes(1,types))||FAILED(dialog->SetTitle(touchtoys::app::Tr(L"\u6dfb\u52a0\u5feb\u6377\u5e94\u7528")))||FAILED(app::ShowCancelableFileDialog(dialog.get(),owner)))return {};
        winrt::com_ptr<IShellItem> item;
        if(FAILED(dialog->GetResult(item.put())))return {};
        PWSTR raw{};
        if(FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&raw))||!raw)return {};
        struct Free{PWSTR p;~Free(){CoTaskMemFree(p);}} free{raw};
        std::filesystem::path path(raw);
        auto ext=path.extension().wstring();
        if(_wcsicmp(ext.c_str(),L".exe")&&_wcsicmp(ext.c_str(),L".lnk"))return {};
        auto name=app::LauncherText(path.stem().wstring(),256);
        auto target=app::LauncherText(path.wstring(),32767);
        if(name.empty()||target.empty())return {};
        return app::LauncherEdit{app::LauncherEditKind::Add,0,std::move(name),std::move(target)};
    }catch(...){return {};}
}
inline std::optional<app::LauncherEdit> PickLauncherOperation(HWND owner,const app::CenterLaunchers& list,uint32_t index){
    if(list.incomplete||index>=list.entries.size())return {};
    std::vector<TASKDIALOG_BUTTON> buttons;
    if(index)buttons.push_back({101,touchtoys::app::Tr(L"\u4e0a\u79fb")});
    if(index+1<list.entries.size())buttons.push_back({102,touchtoys::app::Tr(L"\u4e0b\u79fb")});
    buttons.push_back({104,touchtoys::app::Tr(L"\u7f16\u8f91\u540d\u79f0\u3001\u56fe\u6807\u6216\u6309\u952e\u2026")});
    buttons.push_back({103,touchtoys::app::Tr(L"\u79fb\u9664\u5feb\u6377\u9879")});
    TASKDIALOGCONFIG cfg{};cfg.cbSize=sizeof(cfg);cfg.hwndParent=owner;
    cfg.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION;cfg.dwCommonButtons=TDCBF_CANCEL_BUTTON;
    cfg.pszWindowTitle=touchtoys::app::Tr(L"\u7f16\u8f91\u5feb\u6377\u9879");cfg.pszMainInstruction=list.entries[index].name.c_str();
    cfg.pszContent=touchtoys::app::Tr(L"\u91cd\u65b0\u6392\u5e8f\u6216\u79fb\u9664\u6b64\u5feb\u6377\u9879\uff0c\u4e0d\u4f1a\u4fee\u6539\u539f\u5e94\u7528\u53ca\u5176\u6587\u4ef6\u3002");
    cfg.pButtons=buttons.data();cfg.cButtons=UINT(buttons.size());cfg.nDefaultButton=IDCANCEL;
    int button{};
    if(app::ModalCancellationSession::Cancelled())return {};
    const auto hr=TaskDialogIndirect(&cfg,&button,nullptr,nullptr);
    app::ModalCancellationSession::NotifyUnwind();
    if(FAILED(hr)||app::ModalCancellationSession::Cancelled())return {};
    if(button==103&&app::LifecycleMessageBox(owner,touchtoys::app::Tr(L"\u4ece TouchToys \u79fb\u9664\u6b64\u5feb\u6377\u9879\uff1f"),L"TouchToys",MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)!=IDYES)return {};
    switch(button){
    case 101:return app::LauncherEdit{app::LauncherEditKind::Up,index,{},{}};
    case 102:return app::LauncherEdit{app::LauncherEditKind::Down,index,{},{}};
    case 103:return app::LauncherEdit{app::LauncherEditKind::Remove,index,{},{}};
    case 104:return PickLauncherProperties(owner,&list.entries[index],index);
    default:return {};
    }
}
}