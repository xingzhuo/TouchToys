#pragma once
#include "launcher_shortcut.h"
#include <shlobj.h>
namespace touchtoys::app {
enum class CenterTool:UINT { Screenshot=1,Cast,Calculator,Camera,Recorder,TaskManager,SystemSettings,AppSettings,TouchKeyboard,SingleClick,Touchpad,Ball,Ark,Dial,Gamepad,Stage,Overview };
inline input::CustomAction CenterToolChord(CenterTool tool){
    if(tool==CenterTool::Screenshot)return {input::CustomKind::Shortcut,{}, {VK_LWIN,VK_SHIFT,'S'}};
    if(tool==CenterTool::Cast)return {input::CustomKind::Shortcut,{}, {VK_LWIN,'K'}};
    return {};
}
inline const wchar_t* CenterToolUri(CenterTool tool)noexcept{
    switch(tool){
    case CenterTool::Calculator:return L"calculator:";
    case CenterTool::Camera:return L"microsoft.windows.camera:";
    case CenterTool::Recorder:return L"shell:AppsFolder\\Microsoft.WindowsSoundRecorder_8wekyb3d8bbwe!App";
    case CenterTool::SystemSettings:return L"ms-settings:";
    default:return nullptr;
    }
}
inline bool CenterToolAllowed(CenterTool tool,bool focus,bool display,bool pad,bool ball,bool ark,bool dial,bool gamepad)noexcept{
    switch(tool){
    case CenterTool::Screenshot:case CenterTool::Cast:return focus;
    case CenterTool::Touchpad:return display&&pad;
    case CenterTool::Ball:return display&&ball;
    case CenterTool::Ark:return display&&ark;
    case CenterTool::Dial:return display&&dial;
    case CenterTool::Gamepad:return display&&gamepad;
    case CenterTool::Calculator:case CenterTool::Camera:case CenterTool::Recorder:case CenterTool::TaskManager:
    case CenterTool::SystemSettings:case CenterTool::AppSettings:case CenterTool::TouchKeyboard:case CenterTool::SingleClick:
    case CenterTool::Stage:case CenterTool::Overview:return true;
    default:return false;
    }
}
inline bool ReadSingleClick()noexcept{
    SHELLSTATE state{};SHGetSetSettings(&state,SSF_DOUBLECLICKINWEBVIEW,FALSE);
    return !state.fDoubleClickInWebView;
}
template<class Guard>
bool ToggleSingleClick(bool expected,Guard&& allowed)noexcept{
    if(!allowed())return false;
    SHELLSTATE state{};SHGetSetSettings(&state,SSF_DOUBLECLICKINWEBVIEW,FALSE);
    if(bool(!state.fDoubleClickInWebView)!=expected||!allowed())return false;
    state.fDoubleClickInWebView=expected;
    SHGetSetSettings(&state,SSF_DOUBLECLICKINWEBVIEW,TRUE);
    return ReadSingleClick()!=expected;
}
inline std::wstring CenterTaskManagerPath(){
    std::wstring path(MAX_PATH,L'\0');
    const auto n=GetSystemDirectoryW(path.data(),UINT(path.size()));
    if(!n||n>=path.size())return {};
    path.resize(n);return path+L"\\Taskmgr.exe";
}
}