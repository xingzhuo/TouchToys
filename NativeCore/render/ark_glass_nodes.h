#pragma once
#include <windows.h>
#include <array>
#include <optional>
#include <string_view>

namespace touchtoys::render {
// Index zero is the Ark main HWND; 1..128 are the exact native bubble slots.
inline std::optional<unsigned> ArkGlassNodeIndex(std::wstring_view title)noexcept{
    constexpr std::wstring_view main=L"TouchToys Native TEST - Ark main",prefix=L"TouchToys Native TEST - Ark bubble ";
    if(title==main)return 0;
    if(!title.starts_with(prefix))return {};
    title.remove_prefix(prefix.size());
    if(title.empty()||title.size()>3||(title.size()>1&&title.front()==L'0'))return {};
    unsigned index=0;
    for(wchar_t c:title){if(c<L'0'||c>L'9')return {};index=index*10+unsigned(c-L'0');}
    if(index>=128)return {};
    return index+1;
}
class ArkGlassNodes {
    std::array<HWND,129> windows_{};
    std::array<bool,129> attached_{};
    unsigned count_{};
public:
    explicit ArkGlassNodes(unsigned bubbleCount)noexcept:count_(bubbleCount<=128?bubbleCount+1:0){}
    unsigned Count()const noexcept{return count_;}
    HWND Window(unsigned i)const noexcept{return i<count_?windows_[i]:nullptr;}
    bool Attached(unsigned i)const noexcept{return i<count_&&attached_[i];}
    bool Add(unsigned i,HWND hwnd)noexcept{
        if(i>=count_||!hwnd||windows_[i])return false;
        for(auto w:windows_)if(w==hwnd)return false;
        windows_[i]=hwnd;return true;
    }
    bool Complete()const noexcept{
        if(!count_)return false;
        for(unsigned i=0;i<count_;++i)if(!windows_[i])return false;
        return true;
    }
    bool MarkAttached(unsigned i,HWND hwnd)noexcept{
        if(i>=count_||!hwnd||!Complete()||Window(i)!=hwnd||Attached(i))return false;
        attached_[i]=true;return true;
    }
    bool MarkDetached(unsigned i,HWND hwnd)noexcept{
        if(Window(i)!=hwnd||!Attached(i))return false;
        attached_[i]=false;return true;
    }
};
inline std::optional<ArkGlassNodes> EnumerateArkGlassNodes(unsigned bubbles,DWORD pid,DWORD thread)noexcept{
    struct Context{ArkGlassNodes nodes;DWORD pid,thread;bool failed{};};
    Context ctx{ArkGlassNodes(bubbles),pid,thread};
    if(!ctx.nodes.Count()||!pid||!thread)return {};
    const BOOL result=EnumWindows([](HWND hwnd,LPARAM lp)->BOOL{
        auto& c=*reinterpret_cast<Context*>(lp);
        DWORD pid{};auto thread=GetWindowThreadProcessId(hwnd,&pid);
        if(pid!=c.pid)return TRUE;
        wchar_t cls[128]{},title[128]{};
        if(!GetClassNameW(hwnd,cls,128))return TRUE;
        if(!std::wstring_view(cls).starts_with(L"TouchToys.Ark.Presentation."))return TRUE;
        if(thread!=c.thread||IsWindowVisible(hwnd)||!GetWindowTextW(hwnd,title,128)){c.failed=true;return FALSE;}
        auto slot=ArkGlassNodeIndex(title);
        if(!slot||!c.nodes.Add(*slot,hwnd)){c.failed=true;return FALSE;}
        return TRUE;
    },reinterpret_cast<LPARAM>(&ctx));
    if(!result||ctx.failed||!ctx.nodes.Complete())return {};
    return ctx.nodes;
}
}
