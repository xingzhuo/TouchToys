#pragma once
#include "../ipc/settings_v2.h"
#include "../ui/native_settings_dialog.h"
#include "../ui/settings_file_dialog.h"
#include "text.h"
namespace touchtoys::app {
// One editor for the resident and the temporary input-free management session.
// The caller owns the writer, the HWND and cancellation/admission lifetime.
template<class Safe,class Before,class Advanced>
bool EditSettings(HWND hwnd,ipc::SettingsServer& writer,Safe safe,Before before,Advanced advanced,bool allowAdvanced,bool inputActive){
    using Result=ui::NativeSettingsResult;
    using Status=ipc::SettingsStatus;
    auto report=[&](const wchar_t* message,bool ok){
        if(safe())LifecycleMessageBox(hwnd,Tr(message),L"TouchToys",MB_OK|(ok?MB_ICONINFORMATION:MB_ICONWARNING));
    };
    if(!safe())return false;
    auto [frame,raw]=writer.ReadForEdit();
    auto fields=frame.code==uint32_t(Status::Ok)?ReadNativeSettings(raw):std::nullopt;
    if(!fields){if(frame.code==uint32_t(Status::Ok)&&allowAdvanced){advanced();return safe();}report(L"\u539f\u751f\u8bbe\u7f6e\u5199\u5165\u670d\u52a1\u4e0d\u53ef\u7528",false);return false;}
    before();
    if(!safe())return false;
    NativeSettingsEdit edit;
    const auto result=ui::ShowNativeSettings(hwnd,*fields,edit,allowAdvanced);
    if(!safe())return false;
    if(result==Result::Advanced){if(allowAdvanced)advanced();return safe();}
    if(result==Result::Export){
        auto path=ui::PickSettingsFile(hwnd,true);if(!path||!safe())return safe();
        auto [latest,bytes]=writer.ReadForEdit();
        const bool ok=latest.code==uint32_t(Status::Ok)&&ui::ExportSettingsFile(*path,bytes);
        report(ok?L"\u5bfc\u51fa\u5b8c\u6210\u3002":L"\u5bfc\u51fa\u5931\u8d25\uff0c\u8bf7\u9009\u62e9\u65b0\u7684\u6587\u4ef6\u540d\u3002",ok);
        return ok&&safe();
    }
    auto saved=Status::Ok;
    if(result==Result::Import||result==Result::Reset||result==Result::ResetKeepLaunchers){
        std::optional<std::string> importing;
        if(result==Result::Import){
            auto path=ui::PickSettingsFile(hwnd,false);if(!path||!safe())return safe();
            importing=ui::ReadSettingsImport(*path);
            if(!importing){report(L"\u65e0\u6cd5\u5bfc\u5165\uff1a\u9700\u8981\u5b8c\u6574\u7684 Schema 11 JSON \u914d\u7f6e\u3002",false);return false;}
        }
        if(LifecycleMessageBox(hwnd,Tr(L"\u6b64\u64cd\u4f5c\u5c06\u66ff\u6362\u5f53\u524d\u914d\u7f6e\uff0c\u81ea\u52a8\u5907\u4efd\u539f\u6587\u4ef6\u5e76\u6682\u505c\u8f93\u5165\u670d\u52a1\u3002\u7ee7\u7eed\uff1f"),L"TouchToys",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)!=IDYES||!safe())return safe();
        saved=writer.CommitNativeReplacement(frame.revision,importing?std::optional<std::string_view>(*importing):std::nullopt,result==Result::ResetKeepLaunchers,true);
        if(saved==Status::Ok)report(L"\u914d\u7f6e\u5df2\u66ff\u6362\uff0c\u539f\u914d\u7f6e\u5df2\u5907\u4efd\u3002",true);
    }else if(result==Result::Save&&!edit.Empty()){
        bool allowShared=!inputActive;
        if(edit.InputSettings()&&inputActive){
            allowShared=LifecycleMessageBox(hwnd,Tr(L"\u8f93\u5165\u6216\u5171\u4eab\u5916\u89c2\u66f4\u6539\u5c06\u6682\u505c\u539f\u751f\u8f93\u5165\u670d\u52a1\uff08\u5982\u5df2\u542f\u7528\uff09\uff0c\u9700\u624b\u52a8\u6062\u590d\u3002\u7ee7\u7eed\uff1f"),L"TouchToys",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)==IDYES;
            if(!allowShared||!safe())return safe();
        }
        saved=writer.CommitNativeSettings(frame.revision,edit,allowShared);
    }
    if(saved!=Status::Ok)report(saved==Status::Stale?L"\u8bbe\u7f6e\u5df2\u53d8\u66f4\uff0c\u8bf7\u91cd\u65b0\u6253\u5f00\u8bbe\u7f6e\u3002":L"\u4fdd\u5b58\u8bbe\u7f6e\u5931\u8d25\u3002",false);
    // Editing failure need not stop the service on a safe desktop: the saved
    // file, not an attempted edit, determines the subsequent route.
    return safe();
}
}
