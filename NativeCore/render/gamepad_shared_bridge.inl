// Included by original_glass_bridge.cpp, after the shared multi-node helpers.
// The caller owns the delivered handles; the session retains the opened GPU
// input and a duplicate revoke event across layout generations.
extern "C" __declspec(dllexport) int WINAPI TT_GamepadGlassPrepareSharedV1(HWND hwnd)noexcept{
    ApiLock lock;
    if(!lock.held||active||(arkActive&&(!arkActive->OnThread()||!arkActive->gamepad||!arkActive->shared||!arkActive->layoutSuspended)))return -1;
    using namespace touchtoys::app;
    const DWORD pid=GetCurrentProcessId(),thread=GetCurrentThreadId();
    if(IsWindowVisible(hwnd)||(!GamepadSharedIdentity(hwnd,pid,thread,GamepadNodeRole::Control)&&!GamepadSharedIdentity(hwnd,pid,thread,GamepadNodeRole::Selector))||
        (GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_LAYERED)||GetPropW(hwnd,GamepadSharedPrepared))return 0;
    RECT r{};if(!GetClientRect(hwnd,&r)||r.right<=0||r.bottom<=0||r.right>2048||r.bottom>2048)return 0;
    auto region=CreateRectRgn(0,0,0,0);if(!region)return 0;
    const auto kind=GetWindowRgn(hwnd,region);DeleteObject(region);
    if(kind==ERROR||kind==NULLREGION)return 0;
    DWORD affinity{};
    if(!GetWindowDisplayAffinity(hwnd,&affinity)||affinity!=WDA_NONE)return 0;
    if(SetWindowDisplayAffinity(hwnd,WDA_EXCLUDEFROMCAPTURE)&&GetWindowDisplayAffinity(hwnd,&affinity)&&
        affinity==WDA_EXCLUDEFROMCAPTURE&&SetPropW(hwnd,GamepadSharedPrepared,reinterpret_cast<HANDLE>(UINT_PTR(1))))return 1;
    RemovePropW(hwnd,GamepadSharedPrepared);
    return SetWindowDisplayAffinity(hwnd,WDA_NONE)&&GetWindowDisplayAffinity(hwnd,&affinity)&&affinity==WDA_NONE?0:-1;
}
extern "C" __declspec(dllexport) int WINAPI TT_GamepadGlassUnprepareSharedV1(HWND hwnd)noexcept{
    ApiLock lock;using namespace touchtoys::app;
    const DWORD pid=GetCurrentProcessId(),thread=GetCurrentThreadId();
    if(!lock.held||active||arkActive||IsWindowVisible(hwnd)||
        (!GamepadSharedIdentity(hwnd,pid,thread,GamepadNodeRole::Control)&&!GamepadSharedIdentity(hwnd,pid,thread,GamepadNodeRole::Selector))||
        GetPropW(hwnd,GamepadSharedPrepared)!=reinterpret_cast<HANDLE>(UINT_PTR(1)))return -1;
    RemovePropW(hwnd,GamepadSharedPrepared);
    DWORD affinity{};
    return SetWindowDisplayAffinity(hwnd,WDA_NONE)&&GetWindowDisplayAffinity(hwnd,&affinity)&&affinity==WDA_NONE?1:-1;
}
extern "C" __declspec(dllexport) int WINAPI TT_GamepadGlassBeginSharedV1(
    const GUID* token,DWORD backendPid,uint32_t layout,const SharedBackdropDescriptor* descriptor,const RECT* bounds,
    HANDLE texture,HANDLE sharedRevoke,const GlassStyle* style,HANDLE* callerWake)noexcept{
    ApiLock lock;using namespace touchtoys::app;
    if(!callerWake)return -1;
    *callerWake=nullptr;
    if(!lock.held||active||arkActive||nextGeneration==UINT32_MAX)return -1;
    if(!token||InlineIsEqualGUID(*token,GUID{})||!backendPid||backendPid==GetCurrentProcessId()||!layout||
        !descriptor||!descriptor->Valid()||!bounds||!texture||!sharedRevoke||texture==sharedRevoke||!style||!ValidStyle(*style))return 0;
    try{
        auto actual=EnumerateGamepadHostNodes(GetCurrentProcessId());if(!actual)return 0;
        auto first=std::find_if(actual->begin(),actual->end(),[](auto n){return n.role!=GamepadNodeRole::Shield;});
        if(first==actual->end())return 0;
        SharedDemandMonitor scope{MonitorFromWindow(first->hwnd,MONITOR_DEFAULTTONULL),*bounds};
        if(!scope.Current()||int64_t(bounds->right)-bounds->left!=descriptor->width||int64_t(bounds->bottom)-bounds->top!=descriptor->height)return 0;
        auto inventory=BuildGamepadSharedInventory(GetCurrentProcessId(),*actual,scope,true);
        if(!inventory||inventory->demand.front().thread!=GetCurrentThreadId())return 0;
        winrt::handle backend{OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,backendPid)};
        if(!VerifiedHybridBackdropProcess(backend.get(),L"TouchToysNativeManual.exe"))return 0;
        winrt::handle leaseRevoke{OpenEventW(SYNCHRONIZE,FALSE,PresentationLease::EventName(*token).c_str())};
        HANDLE duplicate{};
        if(!DuplicateHandle(GetCurrentProcess(),sharedRevoke,GetCurrentProcess(),&duplicate,SYNCHRONIZE,FALSE,0))return 0;
        winrt::handle sharedRevoked{duplicate};
        auto session=std::make_unique<ArkSession>(inventory->visual,*style,winrt::handle{},std::move(backend),std::move(leaseRevoke),std::move(sharedRevoked),true);
        session->gamepad=true;session->sharedScope=scope;session->layoutGeneration=layout;session->gamepadFull=std::move(inventory->full);
        if(!session->InventoryLive()||!session->frame||!session->host.InstallSharedBackdrop(scope.monitor,*descriptor,texture,descriptor->generation))return 0;
        arkActive=session.release();arkActive->generation=++nextGeneration;arkActive->backdropGeneration=descriptor->generation;
        for(unsigned i=0;i<arkActive->nodes.Count();++i)if(!SetPropW(arkActive->nodes.Window(i),GamepadSharedBound,reinterpret_cast<HANDLE>(UINT_PTR(layout)))){FailArk(*arkActive);return -1;}
        HANDLE wake{};
        if(!DuplicateHandle(GetCurrentProcess(),arkActive->frame.get(),GetCurrentProcess(),&wake,SYNCHRONIZE,FALSE,0)){FailArk(*arkActive);return -1;}
        *callerWake=wake;return 1;
    }catch(...){if(arkActive&&arkActive->OnThread())FailArk(*arkActive);return -1;}
}
// Caller must have received the backend pause ticket and hidden all old HWNDs.
extern "C" __declspec(dllexport) int WINAPI TT_GamepadGlassSuspendSharedV1(uint32_t layout)noexcept{
    ApiLock lock;
    if(!lock.held||!arkActive||!arkActive->OnThread())return -1;
    auto& s=*arkActive;
    if(!s.shared||!s.gamepad||!s.InventoryLive()||s.layoutGeneration!=layout||layout==UINT32_MAX){FailArk(s);return -1;}
    for(const auto& n:s.gamepadFull)if(!IsWindow(n.hwnd)||IsWindowVisible(n.hwnd)){FailArk(s);return -1;}
    for(unsigned i=0;i<s.nodes.Count();++i){
        const auto h=s.nodes.Window(i);
        if(s.nodes.Attached(i)){
            s.host.Detach(h);
            if(!s.host.Healthy()||s.host.HasSurface(h)||!s.nodes.MarkDetached(i,h)||
                RemovePropW(h,NodeAttached(s))!=reinterpret_cast<HANDLE>(UINT_PTR(s.generation))){FailArk(s);return -1;}
        }
        RemovePropW(h,NodePresented(s));RemovePropW(h,SharedNodeMarker(s));RemovePropW(h,touchtoys::app::GamepadSharedBound);RemovePropW(h,touchtoys::app::GamepadSharedInputReady);
    }
    if(!s.host.DrainSharedLayout(s.sharedScope.monitor)){FailArk(s);return -1;}
    s.layoutSuspended=true;return 1;
}
extern "C" __declspec(dllexport) int WINAPI TT_GamepadGlassRebindSharedV1(uint32_t next)noexcept{
    ApiLock lock;using namespace touchtoys::app;
    if(!lock.held||!arkActive||!arkActive->OnThread())return -1;
    auto& s=*arkActive;
    try{
        if(!s.shared||!s.gamepad||!s.Live()||!s.layoutSuspended||s.layoutGeneration==UINT32_MAX||next!=s.layoutGeneration+1||
            nextGeneration==UINT32_MAX||std::any_of(s.gamepadFull.begin(),s.gamepadFull.end(),[](auto n){return IsWindow(n.hwnd)!=FALSE;})){FailArk(s);return -1;}
        auto actual=EnumerateGamepadHostNodes(GetCurrentProcessId());
        auto inventory=actual?BuildGamepadSharedInventory(GetCurrentProcessId(),*actual,s.sharedScope,true):std::nullopt;
        if(!inventory||inventory->demand.front().thread!=s.thread||!s.host.DrainSharedLayout(s.sharedScope.monitor)){FailArk(s);return -1;}
        s.nodes=inventory->visual;s.gamepadFull=std::move(inventory->full);s.layoutGeneration=next;
        s.generation=++nextGeneration;s.layoutSuspended=false;
        for(unsigned i=0;i<s.nodes.Count();++i)if(!SetPropW(s.nodes.Window(i),GamepadSharedBound,reinterpret_cast<HANDLE>(UINT_PTR(next)))){FailArk(s);return -1;}
        return 1;
    }catch(...){FailArk(s);return -1;}
}
