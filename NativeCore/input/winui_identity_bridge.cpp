#include "app_identity.h"
#include <algorithm>
using namespace touchtoys::input;
namespace {

struct FrameTarget{DWORD parent;std::wstring target;};
BOOL CALLBACK FindFrameTarget(HWND child,LPARAM context){
    auto& state=*reinterpret_cast<FrameTarget*>(context);
    try{
        DWORD pid{};GetWindowThreadProcessId(child,&pid);
        if(pid==state.parent)return TRUE;
        auto id=ReadProcessIdentity(pid);
        if(id.aumid.find(L'!')==id.aumid.npos)return TRUE;
        state.target=std::move(id.aumid);return FALSE;
    }catch(...){return TRUE;}
}
}
extern "C" __declspec(dllexport) int WINAPI TT_WindowIdentityV1(HWND hwnd,wchar_t* target,UINT targetCapacity,wchar_t* path,UINT pathCapacity) noexcept{
    if(!target||!path||targetCapacity<32768||pathCapacity<32768)return -1;
    *target=*path=L'\0';
    try{
        DWORD pid{};if(!hwnd||!IsWindow(hwnd)||!GetWindowThreadProcessId(hwnd,&pid))return 0;
        auto id=ReadProcessIdentity(pid);
        auto primary=id.aumid.empty()?id.path:id.aumid;
        auto image=std::move(id.path);
        // Legacy returns only the first packaged child identity of ApplicationFrameHost.
        const auto slash=primary.find_last_of(L"\\/");
        if(CompareStringOrdinal(primary.c_str()+(slash==primary.npos?0:slash+1),-1,L"ApplicationFrameHost.exe",-1,TRUE)==CSTR_EQUAL){
            FrameTarget frame{pid,{}};EnumChildWindows(hwnd,FindFrameTarget,reinterpret_cast<LPARAM>(&frame));if(!frame.target.empty())primary=std::move(frame.target);
        }
        DWORD current{};if(!GetWindowThreadProcessId(hwnd,&current)||current!=pid)return 0;
        if(primary.size()>=targetCapacity||image.size()>=pathCapacity)return -1;
        std::copy(primary.begin(),primary.end(),target);target[primary.size()]=0;
        std::copy(image.begin(),image.end(),path);path[image.size()]=0;return 1;
    }catch(...){return -1;}
}