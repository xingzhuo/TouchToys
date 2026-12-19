#pragma once
#include "../input/tablet_device_scan.h"
#include <commctrl.h>
#include "../app/modal_cancellation.h"
namespace touchtoys::ui {
inline std::wstring TabletDisplayText(std::wstring text){
    for(auto& c:text)if(c<32||c==127)c=L' ';
    if(text.size()>1024)text.resize(1024);
    return text;
}
inline std::optional<size_t> PickTabletDevice(HWND hwnd,const wchar_t* instruction,const wchar_t* content,const std::vector<std::wstring>& labels){
    if(labels.empty()||labels.size()>17||app::ModalCancellationSession::Cancelled())return {};
    std::vector<TASKDIALOG_BUTTON> buttons;
    for(size_t i=0;i<labels.size();++i)buttons.push_back({int(100+i),labels[i].c_str()});
    TASKDIALOGCONFIG dialog{};dialog.cbSize=sizeof(dialog);dialog.hwndParent=hwnd;
    dialog.dwFlags=TASKDIALOG_FLAGS(TDF_ALLOW_DIALOG_CANCELLATION|TDF_NO_DEFAULT_RADIO_BUTTON|TDF_SIZE_TO_CONTENT);
    dialog.dwCommonButtons=TASKDIALOG_COMMON_BUTTON_FLAGS(TDCBF_OK_BUTTON|TDCBF_CANCEL_BUTTON);
    dialog.pszWindowTitle=L"TouchToys - tablet device adaptation";
    dialog.pszMainInstruction=instruction;dialog.pszContent=content;
    dialog.cRadioButtons=UINT(buttons.size());dialog.pRadioButtons=buttons.data();dialog.nDefaultButton=IDCANCEL;
    int button{},radio{};
    dialog.pfCallback=[](HWND window,UINT message,WPARAM,LPARAM,LONG_PTR)->HRESULT{
        if(message==TDN_CREATED&&app::ModalCancellationSession::Cancelled())PostMessageW(window,WM_CLOSE,0,0);
        return S_OK;
    };
    const auto hr=TaskDialogIndirect(&dialog,&button,&radio,nullptr);
    app::ModalCancellationSession::NotifyUnwind();
    if(FAILED(hr)||app::ModalCancellationSession::Cancelled()||button!=IDOK||radio<100||size_t(radio-100)>=labels.size())return {};
    return size_t(radio-100);
}
struct TabletDeviceChoice {std::wstring reader,target;};
inline std::optional<TabletDeviceChoice> ChooseTabletDevices(HWND hwnd,const input::TabletScanResult& result,bool requireVolume){
    if(result.incomplete||result.readers.empty())return {};
    std::vector<std::wstring> readers;
    std::vector<size_t> indices;
    for(size_t i=0;i<result.readers.size();++i){
        const auto& r=result.readers[i];if(requireVolume&&r.volumes.empty())continue;
        readers.push_back(TabletDisplayText(r.name+L"\n"+r.identity.instance+L"\nValidated volume siblings: "+std::to_wstring(r.volumes.size())));
        indices.push_back(i);
    }
    auto selected=PickTabletDevice(hwnd,L"Choose the chassis button reader",
        L"Only devices exposing the three required chassis button usages are shown. Selection is explicit; nothing is disabled.",readers);
    if(!selected)return {};
    auto const& reader=result.readers[indices[*selected]];
    std::vector<std::wstring> volumes;
    if(!requireVolume)volumes.push_back(L"No volume device (read-only / Restore mode)");
    for(auto const& v:reader.volumes)volumes.push_back(TabletDisplayText(v.instance));
    auto volume=PickTabletDevice(hwnd,L"Choose the separate volume consumer device",
        L"Only healthy Consumer Control children sharing this reader's immediate parent are listed. Actual suppression requires separate permission.",volumes);
    if(!volume)return {};
    const auto offset=requireVolume?0u:1u;
    auto target=*volume<offset?std::wstring{}:reader.volumes[*volume-offset].instance;
    return TabletDeviceChoice{reader.path,std::move(target)};
}
}