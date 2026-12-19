#include "overlay_bitmap.h"
#include "shared_backdrop.h"
#include "../app/ark_shared_admission.h"
#include "../app/gamepad_shared_admission.h"
#include <array>
#include <cstdio>
#include <limits>

using namespace touchtoys::render;
extern "C" __declspec(dllimport) int WINAPI TT_BallGlassAttachV1(HWND,const GUID*,DWORD,const GlassStyle*,const OriginalGlassShape*,int,int,const uint8_t*,size_t,HANDLE*)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_BallGlassUpdateV1(const OriginalGlassShape*,int,int,const uint8_t*,size_t)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_BallGlassUpdateWheelV1(const OriginalGlassShape*,const OriginalWheelShape*,int,int,const uint8_t*,size_t)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_BallGlassRenderV1()noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_BallGlassCloseV1()noexcept;

extern "C" __declspec(dllimport) int WINAPI TT_ArkGlassBeginV1(const GUID*,DWORD,unsigned,const GlassStyle*,HANDLE*)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ArkGlassAttachNodeV1(unsigned,HWND,const OriginalGlassShape*,int,int,const uint8_t*,size_t)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ArkGlassUpdateNodeV1(unsigned,HWND,const OriginalGlassShape*,int,int,const uint8_t*,size_t)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ArkGlassDetachNodeV1(unsigned,HWND)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ArkGlassRenderV1()noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ArkGlassWakeV1()noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ArkGlassCloseV1()noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_GamepadGlassBeginV1(const GUID*,DWORD,uint32_t,const GlassStyle*,HANDLE*)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_GamepadGlassNodeV1(HWND,const OriginalGamepadShape*,int,int,const uint8_t*,size_t)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_BallGlassPrepareSharedV1(HWND)noexcept;
extern "C" __declspec(dllimport) uint64_t WINAPI TT_BallGlassPrepareSharedDetailV1()noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_BallGlassUnprepareSharedV1(HWND)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_BallGlassAttachSharedV1(HWND,const GUID*,DWORD,const SharedBackdropDescriptor*,const RECT*,HANDLE,HANDLE,const GlassStyle*,const OriginalGlassShape*,int,int,const uint8_t*,size_t,HANDLE*)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ArkGlassPrepareSharedV1(HWND)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ArkGlassUnprepareSharedV1(HWND)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ArkGlassBeginSharedV1(const GUID*,DWORD,unsigned,const SharedBackdropDescriptor*,const RECT*,HANDLE,HANDLE,const GlassStyle*,HANDLE*)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_GamepadGlassPrepareSharedV1(HWND)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_GamepadGlassUnprepareSharedV1(HWND)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_GamepadGlassBeginSharedV1(const GUID*,DWORD,uint32_t,const SharedBackdropDescriptor*,const RECT*,HANDLE,HANDLE,const GlassStyle*,HANDLE*)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_GamepadGlassSuspendSharedV1(uint32_t)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_GamepadGlassRebindSharedV1(uint32_t)noexcept;
// A separate test process owns two hidden HWNDs. No screen capture or
// presentation app is started, and only two synchronization handles inherit.
static int SharedWindowFixture(HANDLE ready,HANDLE done){
    winrt::handle r{ready},d{done};
    constexpr wchar_t controlClass[]=L"TouchToys.Gamepad.00112233445566778899aabbccddeeff";
    constexpr wchar_t shieldClass[]=L"TouchToys.GamepadShield.Presentation.00112233445566778899aabbccddeeff";
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=controlClass;
    if(!RegisterClassW(&wc))return 2;
    wc.lpszClassName=shieldClass;if(!RegisterClassW(&wc))return 2;
    MONITORINFO mi{sizeof(mi)};
    if(!GetMonitorInfoW(MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY),&mi))return 2;
    const auto x=mi.rcMonitor.left+64,y=mi.rcMonitor.top+64;
    HWND control=CreateWindowExW(WS_EX_TOOLWINDOW,controlClass,L"TouchToys Native TEST - Gamepad overlay",WS_POPUP,x,y,64,48,nullptr,nullptr,wc.hInstance,nullptr);
    HWND shield=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_LAYERED,shieldClass,L"TouchToys Native TEST - Gamepad shield",WS_POPUP,x,y,64,48,nullptr,nullptr,wc.hInstance,nullptr);
    if(!control||!shield||!SetLayeredWindowAttributes(shield,0,1,LWA_ALPHA))return 2;
    auto region=CreateRectRgn(0,0,64,48);
    if(!region||!SetWindowRgn(control,region,FALSE)){if(region)DeleteObject(region);return 2;}
    if(TT_GamepadGlassPrepareSharedV1(control)!=1)return 3;
    if(!SetEvent(r.get()))return 2;
    // Pump messages on the owning thread while the parent reads attributes.
    const auto end=GetTickCount64()+3000;bool finished=false;
    while(GetTickCount64()<end){
        auto now=GetTickCount64();if(now>=end)break;
        HANDLE wait=d.get();const DWORD result=MsgWaitForMultipleObjects(1,&wait,FALSE,DWORD(end-now),QS_ALLINPUT);
        if(result==WAIT_OBJECT_0){finished=true;break;}
        if(result!=WAIT_OBJECT_0+1)break;
        MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
    }
    bool released=TT_GamepadGlassUnprepareSharedV1(control)==1;
    DestroyWindow(control);DestroyWindow(shield);
    return finished&&released?0:4;
}
static bool CrossProcessSharedWindows(){
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    winrt::handle ready{CreateEventW(&sa,TRUE,FALSE,nullptr)},done{CreateEventW(&sa,TRUE,FALSE,nullptr)};
    if(!ready||!done)return false;
    wchar_t exe[32768]{};const auto len=GetModuleFileNameW(nullptr,exe,32768);if(!len||len>=32768)return false;
    std::wstring command=L"\""+std::wstring(exe)+L"\" --shared-window-fixture "+std::to_wstring(UINT_PTR(ready.get()))+L" "+std::to_wstring(UINT_PTR(done.get()));
    SIZE_T size{};InitializeProcThreadAttributeList(nullptr,1,0,&size);
    std::vector<BYTE> storage(size);auto attrs=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if(!InitializeProcThreadAttributeList(attrs,1,0,&size))return false;
    struct Cleanup{LPPROC_THREAD_ATTRIBUTE_LIST p;~Cleanup(){DeleteProcThreadAttributeList(p);}} cleanup{attrs};
    HANDLE inherited[]{ready.get(),done.get()};
    if(!UpdateProcThreadAttribute(attrs,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,inherited,sizeof(inherited),nullptr,nullptr))return false;
    STARTUPINFOEXW startup{};startup.StartupInfo.cb=sizeof(startup);startup.lpAttributeList=attrs;
    PROCESS_INFORMATION pi{};
    if(!CreateProcessW(exe,command.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&startup.StartupInfo,&pi))return false;
    winrt::handle process{pi.hProcess},thread{pi.hThread};
    HANDLE waits[]{ready.get(),process.get()};
    bool verified=false;
    if(WaitForMultipleObjects(2,waits,FALSE,3000)==WAIT_OBJECT_0){
        using namespace touchtoys::app;
        auto full=EnumerateGamepadHostNodes(pi.dwProcessId);
        if(full&&full->size()==2){
            auto visual=std::find_if(full->begin(),full->end(),[](auto n){return n.role==GamepadNodeRole::Control;});
            auto shield=std::find_if(full->begin(),full->end(),[](auto n){return n.role==GamepadNodeRole::Shield;});
            if(visual!=full->end()&&shield!=full->end()){
                DWORD affinity{};BYTE alpha{};DWORD flags{};
                const BOOL affinityOk=GetWindowDisplayAffinity(visual->hwnd,&affinity);
                const BOOL alphaOk=GetLayeredWindowAttributes(shield->hwnd,nullptr,&alpha,&flags);
                auto monitor=MonitorFromWindow(visual->hwnd,MONITOR_DEFAULTTONULL);MONITORINFO mi{sizeof(mi)};
                const bool scopeOk=monitor&&GetMonitorInfoW(monitor,&mi);
                auto inventory=scopeOk?BuildGamepadSharedInventory(pi.dwProcessId,*full,{monitor,mi.rcMonitor},true):std::nullopt;
                std::printf("Cross-process hidden HWND: affinity ok=%d value=%lu alpha ok=%d value=%u flags=%lu inventory=%d\n",int(affinityOk),affinity,int(alphaOk),unsigned(alpha),flags,int(bool(inventory)));
                verified=affinityOk&&affinity==WDA_EXCLUDEFROMCAPTURE&&alphaOk&&alpha==1&&flags==LWA_ALPHA&&inventory&&inventory->demand.size()==1&&inventory->visual.Window(0)==visual->hwnd;
            }
        }
    }
    SetEvent(done.get());
    DWORD exitCode{};
    return WaitForSingleObject(process.get(),3500)==WAIT_OBJECT_0&&GetExitCodeProcess(process.get(),&exitCode)&&exitCode==0&&verified;
}
int wmain(int argc,wchar_t** argv){
    if(argc==4&&std::wstring_view(argv[1])==L"--shared-window-fixture")
        return SharedWindowFixture(reinterpret_cast<HANDLE>(UINT_PTR(_wcstoui64(argv[2],nullptr,10))),reinterpret_cast<HANDLE>(UINT_PTR(_wcstoui64(argv[3],nullptr,10))));
    int failures=0;
    auto check=[&](bool result,const char* description){
        if(!result){++failures;std::printf("FAIL: %s\n",description);}
    };
    GUID token{};token.Data1=1;
    GlassStyle style{};
    OriginalGlassShape shape{0,0,1,1,.5f,1};
    const std::array<uint8_t,4> pixels{0,0,0,0};
    const auto fake=reinterpret_cast<HWND>(UINT_PTR(1));
    HANDLE wake=reinterpret_cast<HANDLE>(UINT_PTR(1));
    check(TT_BallGlassAttachV1(fake,&token,10,&style,&shape,1,1,pixels.data(),4,nullptr)==-1,"missing output rejected");
    check(TT_BallGlassAttachV1(nullptr,&token,10,&style,&shape,1,1,pixels.data(),4,&wake)==0&&!wake,"invalid HWND rejected and output cleared");
    check(TT_BallGlassAttachV1(fake,&token,GetCurrentProcessId(),&style,&shape,1,1,pixels.data(),4,&wake)==0&&!wake,"same process cannot issue permit");
    check(TT_BallGlassAttachV1(fake,&token,10,&style,&shape,1,1,pixels.data(),3,&wake)==0&&!wake,"truncated frame rejected");
    auto bad=shape;bad.radius=1;
    check(TT_BallGlassAttachV1(fake,&token,10,&style,&bad,1,1,pixels.data(),4,&wake)==0&&!wake,"invalid shape rejected");
    style.opacity=std::numeric_limits<float>::quiet_NaN();
    check(TT_BallGlassAttachV1(fake,&token,10,&style,&shape,1,1,pixels.data(),4,&wake)==0&&!wake,"nonfinite style rejected");
    check(TT_BallGlassUpdateV1(&shape,1,1,pixels.data(),4)==0,"update before attachment refused");
    OriginalWheelShape wheel{};
    check(TT_BallGlassUpdateWheelV1(&shape,&wheel,1,1,pixels.data(),4)==-1,"wheel update without attachment refused");
    check(TT_BallGlassRenderV1()==-1,"render before attachment refused");
    check(TT_BallGlassCloseV1()==1&&TT_BallGlassCloseV1()==1,"idle close idempotent");
    style.opacity=1;wake=reinterpret_cast<HANDLE>(UINT_PTR(1));
    check(TT_ArkGlassBeginV1(&token,10,129,&style,&wake)==0&&!wake,"Ark bounded node count");
    check(TT_ArkGlassBeginV1(&token,GetCurrentProcessId(),1,&style,&wake)==0&&!wake,"Ark refuses same-process backend");
    check(TT_ArkGlassBeginV1(&token,10,1,&style,nullptr)==-1,"Ark rejects missing wake output");
    check(TT_ArkGlassAttachNodeV1(0,fake,&shape,1,1,pixels.data(),4)==-1,"Ark refuses attach without session");
    check(TT_ArkGlassUpdateNodeV1(0,fake,&shape,1,1,pixels.data(),4)==-1,"Ark refuses update without session");
    check(TT_ArkGlassDetachNodeV1(0,fake)==-1,"Ark refuses detach without session");
    check(TT_ArkGlassRenderV1()==-1&&TT_ArkGlassWakeV1()==-1,"Ark refuses frame without session");
    check(TT_ArkGlassCloseV1()==1&&TT_ArkGlassCloseV1()==1,"Ark idle close idempotent");
    wake=reinterpret_cast<HANDLE>(UINT_PTR(1));
    check(TT_GamepadGlassBeginV1(&token,10,0,&style,&wake)==0&&!wake,"gamepad zero generation denied");
    check(TT_GamepadGlassBeginV1(&token,GetCurrentProcessId(),1,&style,&wake)==0&&!wake,"gamepad same process denied");
    check(TT_GamepadGlassBeginV1(&token,10,1,&style,nullptr)==-1,"gamepad missing wake output denied");
    OriginalGamepadShape gamepadShape{{2,2,98,98,10,1},OriginalGamepadKind::DPad,2};
    check(TT_GamepadGlassNodeV1(fake,&gamepadShape,100,100,nullptr,0)==-1,"gamepad node update without session denied");
    SharedBackdropDescriptor descriptor{1920,1080,1,{}};
    RECT bounds{0,0,1920,1080};
    check(TT_BallGlassPrepareSharedV1(fake)==0&&TT_BallGlassUnprepareSharedV1(fake)==-1,"invalid shared preparation window denied");
    check(uint32_t(TT_BallGlassPrepareSharedDetailV1())==2&&(TT_BallGlassPrepareSharedDetailV1()>>32)==1,"invalid shared preparation reason retained");
    wake=reinterpret_cast<HANDLE>(UINT_PTR(1));
    check(TT_BallGlassAttachSharedV1(fake,&token,10,&descriptor,&bounds,nullptr,nullptr,&style,&shape,1,1,nullptr,0,&wake)==0&&!wake,"shared attach denies invalid window or handles");
    check(TT_BallGlassAttachSharedV1(fake,&token,10,&descriptor,&bounds,nullptr,nullptr,&style,&shape,1,1,nullptr,0,nullptr)==-1,"shared attach requires output");
    check(TT_BallGlassCloseV1()==1,"shared invalid attach leaves bridge idle");
    // Real hidden HWND only: no capture or external process activation.
    constexpr wchar_t name[]=L"TouchToys.Ball.Presentation.00112233445566778899aabbccddeeff";
    constexpr wchar_t marker[]=L"TouchToys.Atrium.Ball.SharedPrepared.v1";
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=name;
    if(!RegisterClassW(&wc))return 1;
    HWND hidden=CreateWindowExW(WS_EX_TOOLWINDOW,name,L"TouchToys Native TEST - Ball presentation",WS_POPUP,0,0,64,64,nullptr,nullptr,wc.hInstance,nullptr);
    if(!hidden)return 1;
    // Unicode window creation must use the matching Unicode default procedure.
    // This compares the real hidden window captions, not a synthetic string.
    constexpr wchar_t ansiName[]=L"TouchToys.Tests.AnsiDefaultProcedure";
    WNDCLASSW ansiClass{};ansiClass.lpfnWndProc=DefWindowProcA;ansiClass.hInstance=wc.hInstance;ansiClass.lpszClassName=ansiName;
    if(!RegisterClassW(&ansiClass))return 1;
    HWND ansiWindow=CreateWindowExW(0,ansiName,L"TouchToys Native TEST - Ball presentation",WS_POPUP,0,0,64,64,nullptr,nullptr,wc.hInstance,nullptr);
    if(!ansiWindow)return 1;
    wchar_t actualUnicode[128]{},actualAnsi[128]{};
    GetWindowTextW(hidden,actualUnicode,128);GetWindowTextW(ansiWindow,actualAnsi,128);
    check(std::wstring_view(actualUnicode)==L"TouchToys Native TEST - Ball presentation","Unicode default procedure preserves exact caption");
    std::printf("Unicode versus ANSI default procedure: caption match W=%d A=%d\n",
        std::wstring_view(actualUnicode)==L"TouchToys Native TEST - Ball presentation",
        std::wstring_view(actualAnsi)==L"TouchToys Native TEST - Ball presentation");
    DestroyWindow(ansiWindow);UnregisterClassW(ansiName,wc.hInstance);
    check(TT_BallGlassPrepareSharedV1(hidden)==0&&(TT_BallGlassPrepareSharedDetailV1()>>32)==7,"hidden shared window without region reports exact refusal");
    auto rgn=CreateEllipticRgn(0,0,64,64);
    if(!rgn||!SetWindowRgn(hidden,rgn,FALSE)){if(rgn)DeleteObject(rgn);return 1;}
    DWORD before{},after{};
    const bool readable=GetWindowDisplayAffinity(hidden,&before)!=FALSE;
    const int prepared=TT_BallGlassPrepareSharedV1(hidden);
    check(prepared!=1||uint32_t(TT_BallGlassPrepareSharedDetailV1())==7,"successful shared preparation stage retained");
    if(prepared==1){
        check(readable&&before==WDA_NONE&&GetPropW(hidden,marker)==reinterpret_cast<HANDLE>(UINT_PTR(1))&&
            GetWindowDisplayAffinity(hidden,&after)&&after==WDA_EXCLUDEFROMCAPTURE,"actual hidden shared prepare sets exclusion");
        check(TT_BallGlassUnprepareSharedV1(hidden)==1&&!GetPropW(hidden,marker)&&
            GetWindowDisplayAffinity(hidden,&after)&&after==WDA_NONE,"actual hidden shared unprepare restores exclusion");
        std::printf("Hidden Ball capture exclusion round trip verified\n");
    }else{
        check(prepared==0&&!GetPropW(hidden,marker)&&(!readable||(GetWindowDisplayAffinity(hidden,&after)&&after==before)),
            "unsupported hidden shared prepare leaves original affinity");
        std::printf("Hidden Ball capture exclusion unsupported; clean refusal only\n");
    }
    DestroyWindow(hidden);UnregisterClassW(name,wc.hInstance);
    for(bool pad:{false,true}){
        const wchar_t* cls=pad?L"TouchToys.Touchpad.00112233445566778899aabbccddeeff":L"TouchToys.VirtualDial.00112233445566778899aabbccddeeff";
        const wchar_t* caption=pad?L"TouchToys Native TEST - Touchpad presentation":L"TouchToys Native TEST - Dial presentation";
        const wchar_t* property=pad?L"TouchToys.Atrium.Pad.SharedPrepared.v1":L"TouchToys.Atrium.Dial.SharedPrepared.v1";
        WNDCLASSW roleClass=wc;roleClass.lpszClassName=cls;
        if(!RegisterClassW(&roleClass))return 1;
        HWND node=CreateWindowExW(WS_EX_TOOLWINDOW,cls,caption,WS_POPUP,0,0,64,pad?48:64,nullptr,nullptr,roleClass.hInstance,nullptr);
        if(!node)return 1;
        auto region=CreateRectRgn(0,0,64,pad?48:64);
        if(!region||!SetWindowRgn(node,region,FALSE)){if(region)DeleteObject(region);return 1;}
        const int ready=TT_BallGlassPrepareSharedV1(node);
        DWORD a{};
        if(ready==1){
            check(GetPropW(node,property)==reinterpret_cast<HANDLE>(UINT_PTR(1))&&!GetPropW(node,marker)&&GetWindowDisplayAffinity(node,&a)&&a==WDA_EXCLUDEFROMCAPTURE,"actual role-specific shared exclusion");
            check(TT_BallGlassUnprepareSharedV1(node)==1&&!GetPropW(node,property)&&GetWindowDisplayAffinity(node,&a)&&a==WDA_NONE,"actual role-specific shared exclusion rollback");
        }else check(ready==0&&!GetPropW(node,property),"role-specific unsupported preparation clean refusal");
        std::printf("%s capture exclusion: %s\n",pad?"Pad":"Dial",ready==1?"verified":"clean refusal");
        DestroyWindow(node);UnregisterClassW(cls,roleClass.hInstance);
    }
    using namespace touchtoys::app;
    constexpr wchar_t arkClass[]=L"TouchToys.Ark.Presentation.00112233445566778899aabbccddeeff";
    check(ExactArkSharedSlot(arkClass,L"TouchToys Native TEST - Ark main")==0u&&ExactArkSharedSlot(arkClass,L"TouchToys Native TEST - Ark bubble 127")==128u,"Ark canonical shared slots");
    check(!ExactArkSharedSlot(arkClass,L"TouchToys Native TEST - Ark bubble 128")&&!ExactArkSharedSlot(arkClass,L"TouchToys Native TEST - Ark bubble 01")&&!ExactArkSharedSlot(L"TouchToys.Ark.Presentation.fake",L"TouchToys Native TEST - Ark main"),"Ark malformed shared slots refused");
    check(TT_ArkGlassPrepareSharedV1(fake)==0&&TT_ArkGlassUnprepareSharedV1(fake)==-1,"Ark invalid hidden preparation refused");
    wake=reinterpret_cast<HANDLE>(UINT_PTR(1));
    check(TT_ArkGlassBeginSharedV1(&token,10,129,&descriptor,&bounds,nullptr,nullptr,&style,&wake)==0&&!wake,"Ark shared begin rejects invalid offer");
    check(TT_ArkGlassBeginSharedV1(&token,10,1,&descriptor,&bounds,nullptr,nullptr,&style,nullptr)==-1,"Ark shared begin requires wake output");
    WNDCLASSW arkWc=wc;arkWc.lpszClassName=arkClass;
    if(!RegisterClassW(&arkWc))return 1;
    const auto monitor=MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};if(!GetMonitorInfoW(monitor,&info))return 1;
    SharedDemandMonitor scope{monitor,info.rcMonitor};
    POINT anchor{info.rcMonitor.left+64,info.rcMonitor.top+64};
    std::array<HWND,2> arkNodes{};
    const wchar_t* titles[]{L"TouchToys Native TEST - Ark main",L"TouchToys Native TEST - Ark bubble 0"};
    for(unsigned i=0;i<2;++i){
        arkNodes[i]=CreateWindowExW(WS_EX_TOOLWINDOW,arkClass,titles[i],WS_POPUP,anchor.x,anchor.y,1,1,nullptr,nullptr,arkWc.hInstance,nullptr);
        if(!arkNodes[i])return 1;
        auto region=CreateRectRgn(0,0,1,1);
        if(!region||!SetWindowRgn(arkNodes[i],region,FALSE)){if(region)DeleteObject(region);return 1;}
    }
    const DWORD pid=GetCurrentProcessId();
    check(!EnumerateArkSharedNodes(pid,1),"unprepared Ark inventory denied");
    int first=TT_ArkGlassPrepareSharedV1(arkNodes[0]),second=TT_ArkGlassPrepareSharedV1(arkNodes[1]);
    if(first==1&&second==1){
        auto actual=EnumerateArkSharedNodes(pid,1);
        check(actual&&actual->size()==2&&actual->front().hwnd==arkNodes[0]&&actual->back().hwnd==arkNodes[1],"exact Ark ordered hidden inventory");
        check(actual&&ArkSharedInitialInventory(pid,*actual,anchor,scope),"Ark actual parked and excluded inventory");
        check(!EnumerateArkSharedNodes(pid,0)&&!EnumerateArkSharedNodes(pid,2),"Ark missing or extra slot denied");
        SetWindowPos(arkNodes[1],nullptr,anchor.x+1,anchor.y,1,1,SWP_NOZORDER|SWP_NOACTIVATE);
        check(actual&&!ArkSharedInitialInventory(pid,*actual,anchor,scope),"Ark moved parked node denied");
        SetWindowPos(arkNodes[1],nullptr,anchor.x,anchor.y,1,1,SWP_NOZORDER|SWP_NOACTIVATE);
        check(TT_ArkGlassUnprepareSharedV1(arkNodes[1])==1&&!EnumerateArkSharedNodes(pid,1),"Ark unprepare removes complete inventory");
        DWORD affinity{};
        check(GetWindowDisplayAffinity(arkNodes[1],&affinity)&&affinity==WDA_NONE,"Ark bubble exclusion restored");
        check(TT_ArkGlassUnprepareSharedV1(arkNodes[0])==1,"Ark main exclusion restored");
        std::printf("Ark two-node hidden capture exclusion round trip verified\n");
    }else{
        check(first>=0&&second>=0,"Ark unsupported preparation clean refusal");
        if(first==1)check(TT_ArkGlassUnprepareSharedV1(arkNodes[0])==1,"Ark partial preparation rollback main");
        if(second==1)check(TT_ArkGlassUnprepareSharedV1(arkNodes[1])==1,"Ark partial preparation rollback bubble");
    }
    for(auto h:arkNodes)DestroyWindow(h);UnregisterClassW(arkClass,arkWc.hInstance);
    using touchtoys::app::GamepadNodeRole;
    check(touchtoys::app::ExactGamepadSharedNames(L"TouchToys.Gamepad.00112233445566778899aabbccddeeff",L"TouchToys Native TEST - Gamepad overlay",GamepadNodeRole::Control),"Gamepad canonical visual identity");
    check(!touchtoys::app::ExactGamepadSharedNames(L"TouchToys.Gamepad.00112233445566778899aabbccddeeff",L"TouchToys Native TEST - Gamepad shield",GamepadNodeRole::Shield),"Gamepad cross-role identity refused");
    check(TT_GamepadGlassPrepareSharedV1(fake)==0&&TT_GamepadGlassUnprepareSharedV1(fake)==-1,"Gamepad invalid preparation refused");
    check(TT_GamepadGlassSuspendSharedV1(1)==-1&&TT_GamepadGlassRebindSharedV1(2)==-1,"Gamepad idle suspend/rebind refused");
    wake=reinterpret_cast<HANDLE>(UINT_PTR(1));
    check(TT_GamepadGlassBeginSharedV1(&token,10,1,&descriptor,&bounds,nullptr,nullptr,&style,&wake)==0&&!wake,"Gamepad invalid shared offer refused");
    constexpr wchar_t controlClass[]=L"TouchToys.Gamepad.00112233445566778899aabbccddeeff";
    constexpr wchar_t shieldClass[]=L"TouchToys.GamepadShield.Presentation.00112233445566778899aabbccddeeff";
    WNDCLASSW controlWc=wc;controlWc.lpszClassName=controlClass;
    WNDCLASSW shieldWc=wc;shieldWc.lpszClassName=shieldClass;
    if(!RegisterClassW(&controlWc)||!RegisterClassW(&shieldWc))return 1;
    HWND control=CreateWindowExW(WS_EX_TOOLWINDOW,controlClass,L"TouchToys Native TEST - Gamepad overlay",WS_POPUP,anchor.x,anchor.y,64,48,nullptr,nullptr,wc.hInstance,nullptr);
    HWND shield=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_LAYERED,shieldClass,L"TouchToys Native TEST - Gamepad shield",WS_POPUP,anchor.x,anchor.y,64,48,nullptr,nullptr,wc.hInstance,nullptr);
    if(!control||!shield||!SetLayeredWindowAttributes(shield,0,1,LWA_ALPHA))return 1;
    auto hit=CreateRectRgn(0,0,64,48);
    if(!hit||!SetWindowRgn(control,hit,FALSE)){if(hit)DeleteObject(hit);return 1;}
    check(TT_GamepadGlassPrepareSharedV1(shield)==0,"actual alpha-one shield cannot enter shared visual preparation");
    check(touchtoys::app::GamepadSharedShield(shield,pid,GetCurrentThreadId()),"actual alpha-one shield identity");
    int controlReady=TT_GamepadGlassPrepareSharedV1(control);
    if(controlReady==1){
        auto full=touchtoys::app::EnumerateGamepadHostNodes(pid);
        auto inventory=full?touchtoys::app::BuildGamepadSharedInventory(pid,*full,scope,true):std::nullopt;
        check(inventory&&inventory->full.size()==2&&inventory->visual.Count()==1&&inventory->visual.Window(0)==control&&inventory->demand.size()==1,"real hidden Gamepad visual and shield inventory separated");
        if(!full||!inventory)return 1;
        using touchtoys::app::GamepadSharedBound;
        check(!touchtoys::app::GamepadSharedRebound(*inventory,2),"resume rejects unbound layout");
        SetPropW(control,GamepadSharedBound,reinterpret_cast<HANDLE>(UINT_PTR(2)));
        check(!touchtoys::app::GamepadSharedRebound(*inventory,2),"resume rejects unattached visual");
        SetPropW(control,L"TouchToys.Atrium.Gamepad.Attached.v1",reinterpret_cast<HANDLE>(UINT_PTR(1)));
        check(touchtoys::app::GamepadSharedRebound(*inventory,2)&&!touchtoys::app::GamepadSharedRebound(*inventory,1),"resume checks exact new binding generation");
        SetPropW(control,touchtoys::app::GamepadSharedPresented,reinterpret_cast<HANDLE>(UINT_PTR(7)));
        check(!touchtoys::app::GamepadSharedRebound(*inventory,2),"resume rejects stale current-frame marker");
        check(!touchtoys::app::GamepadSharedFirstFrame(*full,2,7),"hidden layout cannot admit physical input");
        check(!touchtoys::app::GamepadSharedFirstFrame(*full,0,7)&&!touchtoys::app::GamepadSharedFirstFrame(*full,2,0),"first frame requires exact nonzero layout and channel");
        RemovePropW(control,touchtoys::app::GamepadSharedPresented);
        SetPropW(control,L"TouchToys.Atrium.Gamepad.FirstPresent.v1",reinterpret_cast<HANDLE>(UINT_PTR(1)));
        check(!touchtoys::app::GamepadSharedRebound(*inventory,2),"resume rejects stale first-present marker");
        RemovePropW(control,L"TouchToys.Atrium.Gamepad.FirstPresent.v1");
        SetPropW(control,touchtoys::app::GamepadSharedInputReady,reinterpret_cast<HANDLE>(UINT_PTR(7)));
        check(!touchtoys::app::GamepadSharedRebound(*inventory,2),"resume rejects stale input readiness");
        RemovePropW(control,touchtoys::app::GamepadSharedInputReady);
        RemovePropW(control,GamepadSharedBound);RemovePropW(control,L"TouchToys.Atrium.Gamepad.Attached.v1");
        // An extra cooperating overlay must not escape the Gamepad inventory.
        WNDCLASSW foreign=wc;foreign.lpszClassName=L"TouchToys.VirtualDial.00112233445566778899aabbccddeeff";
        if(!RegisterClassW(&foreign))return 1;
        HWND extra=CreateWindowExW(WS_EX_TOOLWINDOW,foreign.lpszClassName,L"TouchToys Native TEST - Dial presentation",WS_POPUP,anchor.x,anchor.y,64,64,nullptr,nullptr,wc.hInstance,nullptr);
        if(!extra)return 1;
        check(!touchtoys::app::EnumerateGamepadHostNodes(pid),"extra cooperating Dial HWND cannot escape Gamepad inventory");
        DestroyWindow(extra);UnregisterClassW(foreign.lpszClassName,wc.hInstance);
        check(touchtoys::app::EnumerateGamepadHostNodes(pid).has_value(),"Gamepad inventory restored after foreign HWND destruction");
        auto reordered=*full;std::reverse(reordered.begin(),reordered.end());
        check(touchtoys::app::SameGamepadSharedInventory(*full,reordered),"full Gamepad inventory order independent");
        reordered[0]=reordered[1];
        check(!touchtoys::app::SameGamepadSharedInventory(*full,reordered),"duplicate replacement denied");
        SetLayeredWindowAttributes(shield,0,55,LWA_ALPHA);
        check(!touchtoys::app::BuildGamepadSharedInventory(pid,*full,scope,true),"changed shield opacity denied");
        SetLayeredWindowAttributes(shield,0,1,LWA_ALPHA);
        check(TT_GamepadGlassUnprepareSharedV1(control)==1&&!touchtoys::app::BuildGamepadSharedInventory(pid,*full,scope,true),"unprepared visual inventory denied");
        DWORD a{};check(GetWindowDisplayAffinity(control,&a)&&a==WDA_NONE,"actual Gamepad visual exclusion restored");
        std::printf("Gamepad visual/shield hidden capture exclusion and input-only alpha verified\n");
    }else check(controlReady==0&&!GetPropW(control,touchtoys::app::GamepadSharedPrepared),"unsupported Gamepad preparation clean refusal");
    DestroyWindow(control);DestroyWindow(shield);
    UnregisterClassW(controlClass,wc.hInstance);UnregisterClassW(shieldClass,wc.hInstance);
    check(CrossProcessSharedWindows(),"cross-process hidden visual exclusion and shield alpha");
    std::printf("OriginalGlassBridge failures: %d\n",failures);
    return failures?1:0;
}
