#include "shared_demand_registry.h"
#include <dxgi1_4.h>
#include "../app/presentation_lease.h"
#include <cstdio>
#include <array>
#include <string>
using namespace touchtoys::render;
using touchtoys::app::PresentationRole;
using touchtoys::app::PresentationLeaseRegistry;

static int Child(HANDLE pipe,HANDLE signal){
    winrt::handle ack{signal};
    winrt::handle read{pipe};
    SharedBackdropDeliveryOffer offer{};DWORD bytes{};
    if(!ReadFile(read.get(),&offer,sizeof(offer),&bytes,nullptr)||bytes!=sizeof(offer))return 2;
    read.close();
    winrt::handle texture{reinterpret_cast<HANDLE>(UINT_PTR(offer.texture))},
        frame{reinterpret_cast<HANDLE>(UINT_PTR(offer.frame))},revoked{reinterpret_cast<HANDLE>(UINT_PTR(offer.revoked))};
    if(!texture||!frame||!revoked||SetEvent(frame.get())||SetEvent(revoked.get()))return 3;
    winrt::com_ptr<IDXGIFactory4> factory;winrt::com_ptr<IDXGIAdapter> adapter;
    if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.put())))||
       FAILED(factory->EnumAdapterByLuid(offer.descriptor.adapter,IID_PPV_ARGS(adapter.put()))))return 4;
    winrt::com_ptr<ID3D11Device> device;winrt::com_ptr<ID3D11DeviceContext> context;
    if(FAILED(D3D11CreateDevice(adapter.get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,device.put(),nullptr,context.put())))return 5;
    auto consumer=SharedBackdropConsumer::Open(device.get(),texture.get(),offer.descriptor,offer.descriptor.generation);
    texture.close();if(!consumer)return 6;
    if(WaitForSingleObject(frame.get(),0)!=WAIT_TIMEOUT||WaitForSingleObject(revoked.get(),0)!=WAIT_TIMEOUT||!SetEvent(ack.get()))return 13;
    HANDLE waits[]{revoked.get(),frame.get()};
    if(WaitForMultipleObjects(2,waits,FALSE,5000)!=WAIT_OBJECT_0+1)return 7;
    D3D11_TEXTURE2D_DESC t{};t.Width=4;t.Height=4;t.MipLevels=1;t.ArraySize=1;t.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    t.SampleDesc.Count=1;t.Usage=D3D11_USAGE_STAGING;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    winrt::com_ptr<ID3D11Texture2D> staging;
    if(FAILED(device->CreateTexture2D(&t,nullptr,staging.put())))return 8;
    if(consumer->Read(offer.descriptor.generation,[&](auto* p){context->CopyResource(staging.get(),p);return true;})!=BackdropTransfer::Ready)return 9;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if(FAILED(context->Map(staging.get(),0,D3D11_MAP_READ,0,&mapped)))return 10;
    bool match=true;
    for(unsigned y=0;y<4;++y){auto row=reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(mapped.pData)+y*mapped.RowPitch);for(unsigned x=0;x<4;++x)match&=row[x]==0xff2468ac;}
    context->Unmap(staging.get(),0);
    if(!match||!SetEvent(ack.get()))return 11;
    // Parent publishes no more frames. Revocation must wake even with no frame.
    if(WaitForSingleObject(revoked.get(),5000)!=WAIT_OBJECT_0)return 12;
    consumer.reset();staging=nullptr;context=nullptr;device=nullptr;
    return 0;
}
// Two independently retained test processes consume the same synthetic source.
// The two shared handles and wake/revoke events are separate.
struct FanoutChild{
    winrt::handle process,writer,ack;
    DWORD pid{};
    GUID token{};
    std::shared_ptr<SharedBackdropDelivery> delivery;
    bool Launch(HWND owner,uint32_t generation,PresentationLeaseRegistry& leases,PresentationRole role){
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        HANDLE rp{},wp{};if(!CreatePipe(&rp,&wp,&sa,0))return false;
        winrt::handle reader{rp};writer.attach(wp);ack.attach(CreateEventW(&sa,FALSE,FALSE,nullptr));
        if(!ack||!SetHandleInformation(wp,HANDLE_FLAG_INHERIT,0))return false;
        wchar_t exe[32768]{};auto len=GetModuleFileNameW(nullptr,exe,32768);if(!len||len>=32768)return false;
        std::wstring command=L"\""+std::wstring(exe)+L"\" --consumer "+std::to_wstring(UINT_PTR(rp))+L" "+std::to_wstring(UINT_PTR(ack.get()));
        SIZE_T size{};InitializeProcThreadAttributeList(nullptr,1,0,&size);
        std::vector<BYTE> storage(size);auto attrs=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if(!InitializeProcThreadAttributeList(attrs,1,0,&size))return false;
        struct Cleanup{LPPROC_THREAD_ATTRIBUTE_LIST p;~Cleanup(){DeleteProcThreadAttributeList(p);}} cleanup{attrs};
        HANDLE inherited[]{rp,ack.get()};
        if(!UpdateProcThreadAttribute(attrs,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,inherited,sizeof(inherited),nullptr,nullptr))return false;
        STARTUPINFOEXW startup{};startup.StartupInfo.cb=sizeof(startup);startup.lpAttributeList=attrs;
        PROCESS_INFORMATION pi{};
        if(!CreateProcessW(exe,command.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&startup.StartupInfo,&pi))return false;
        process.attach(pi.hProcess);winrt::handle thread{pi.hThread};reader.close();pid=pi.dwProcessId;
        auto grant=leases.Confirmed()?leases.AcquireExclusive(role,owner,pid):leases.Acquire(role,owner,pid);if(!grant)return false;token=*grant;
        auto* lease=leases.Match(role,token,pid);if(!lease)return false;
        auto exact=lease->BackdropProcess(token,pid);
        delivery=std::make_shared<SharedBackdropDelivery>();
        return exact&&delivery->Begin(exact.get(),pid,generation);
    }
    bool Send(const SharedBackdropDeliveryOffer& offer){
        DWORD sent{};bool ok=WriteFile(writer.get(),&offer,sizeof(offer),&sent,nullptr)&&sent==sizeof(offer);
        writer.close();return ok;
    }
    bool Ack()const noexcept{return WaitForSingleObject(ack.get(),2000)==WAIT_OBJECT_0;}
    bool Exited()const noexcept{DWORD code=99;return WaitForSingleObject(process.get(),2000)==WAIT_OBJECT_0&&GetExitCodeProcess(process.get(),&code)&&code==0;}
    ~FanoutChild(){writer.close();if(delivery)delivery->Revoke();}
};
static bool ObserveRoleExit(HWND owner,PresentationLeaseRegistry& leases,PresentationRole role,DWORD pid){
    const auto until=GetTickCount64()+2000;
    const auto message=touchtoys::app::PresentationLease::ExitMessage;
    do{
        MSG m{};
        while(PeekMessageW(&m,owner,message,message,PM_REMOVE)){
            if(m.wParam==static_cast<WPARAM>(role)&&m.lParam==static_cast<LPARAM>(pid))
                return leases.ObserveExitNotice(m.wParam,m.lParam);
        }
        const auto now=GetTickCount64();if(now>=until)break;
        MsgWaitForMultipleObjectsEx(0,nullptr,static_cast<DWORD>(until-now),QS_POSTMESSAGE,MWMO_INPUTAVAILABLE);
    }while(GetTickCount64()<until);
    return false;
}
static bool TestRemoteFanout(HWND owner,ID3D11Device* device,ID3D11DeviceContext* context,ID3D11Texture2D* source){
    PresentationLeaseRegistry leases;SharedBackdropFanout fanout;FanoutChild a,b;
    if(!a.Launch(owner,51,leases,PresentationRole::Ball)||!b.Launch(owner,52,leases,PresentationRole::Dial))return false;
    const bool roleIdentity=!leases.Confirmed()&&!leases.SoleHeldRole()&&
        leases.MatchRole(a.token,a.pid)==PresentationRole::Ball&&leases.MatchRole(b.token,b.pid)==PresentationRole::Dial&&
        !leases.MatchRole(a.token,b.pid)&&!leases.MatchRole(GUID{},a.pid)&&leases.Match(PresentationRole::Ball,a.token,a.pid)&&
        leases.Match(PresentationRole::Dial,b.token,b.pid)&&!leases.Match(PresentationRole::Dial,a.token,a.pid)&&
        !leases.Match(PresentationRole::Ball,b.token,a.pid)&&!leases.Acquire(PresentationRole::Pad,owner,a.pid)&&
        !leases.AcquireExclusive(PresentationRole::Pad,owner,GetCurrentProcessId())&&!leases.Acquire(PresentationRole::Ball,owner,b.pid)&&!leases.Acquire(PresentationRole::Count,owner,a.pid)&&
        !leases.ObserveExitNotice(static_cast<WPARAM>(PresentationRole::Ball),a.pid);
    SharedDemandRegistry registry;
    const auto monitor=MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};if(!GetMonitorInfoW(monitor,&mi))return false;
    SharedDemandMonitor scope{monitor,mi.rcMonitor};
    auto demand=[&](FanoutChild& child,uint32_t gen){
        return std::make_unique<SharedBackdropDemand>(child.pid,gen,scope,std::vector<SharedDemandNode>{},
            []()->std::optional<std::vector<SharedDemandNode>>{return {};},[](){return true;},child.delivery);
    };
    // This fixture validates registry identity/lifetime only; empty inventory
    // is deliberately inadmissible to the actual RenderHost.
    if(!registry.Add(demand(a,51))||registry.Add(demand(a,52))||registry.Add(demand(b,51))||!registry.Add(demand(b,52)))return false;
    const bool registered=registry.Count()==2&&registry.UsesMonitor(monitor)&&registry.AnyActive()&&
        registry.Find(a.pid)->demand->Generation()==51&&!registry.Find(0)&&!registry.EraseExited(a.pid,51);
    // An unknown inventory blocks new admission even after records are revoked.
    const bool privacyLatched=!registry.CheckPrivacy()&&!registry.CheckPrivacy();
    auto oa=fanout.Export(device,context,4,4,51,a.delivery);
    auto ob=fanout.Export(device,context,4,4,52,b.delivery);
    if(!oa||!ob||!a.Send(*oa)||!b.Send(*ob)||!a.Ack()||!b.Ack())return false;
    const bool bothHeld=fanout.Count()==2&&fanout.ReservedBytes()==128&&!fanout.ObserveExit(51)&&!fanout.ObserveExit(52);
    unsigned ready=0;
    fanout.Publish(source,[&](uint32_t,BackdropTransfer result)noexcept{if(result==BackdropTransfer::Ready)++ready;});
    if(ready!=2||!a.Ack()||!b.Ack())return false;
    const bool roleRevoke=leases.Revoke(PresentationRole::Ball)&&!leases.Match(PresentationRole::Ball,a.token,a.pid)&&
        leases.Find(PresentationRole::Ball)->Held()&&!leases.AcquireExclusive(PresentationRole::Ark,owner,GetCurrentProcessId())&&leases.Match(PresentationRole::Dial,b.token,b.pid)&&
        !leases.Acquire(PresentationRole::Ark,owner,a.pid)&&!leases.ObserveExitNotice(static_cast<WPARAM>(PresentationRole::Dial),a.pid);
    if(!fanout.End(51))return false;
    registry.Find(a.pid)->active=false;registry.Find(a.pid)->demand->Revoke();
    const bool heldRegistry=!registry.EraseExited(a.pid,51)&&registry.UsesMonitor(monitor)&&registry.Find(b.pid)->active;
    // End retains the reservation, even if the child has already exited.
    // Only explicit ObserveExit releases its logical byte and slot budget.
    const bool isolated=fanout.Count()==2&&fanout.ReservedBytes()==128&&fanout.HasDelivery(51)&&
        !fanout.Healthy(51)&&fanout.Healthy(52)&&b.delivery->Live(52)&&
        !fanout.Begin(device,context,4,4,51);
    if(!a.Exited()||!a.delivery->Exited()||!registry.Find(a.pid)->demand->ExitedWithNoWindows()||b.delivery->Exited()||!fanout.ObserveExit(51)||!ObserveRoleExit(owner,leases,PresentationRole::Ball,a.pid))return false;
    const bool exactRegistryExit=!registry.EraseExited(a.pid,52)&&registry.EraseExited(a.pid,51)&&!registry.Find(a.pid)&&registry.UsesMonitor(monitor)&&!registry.CheckPrivacy()&&!registry.Add(demand(a,53));
    const bool reclaimed=leases.SoleHeldRole()==PresentationRole::Dial&&leases.MatchRole(b.token,b.pid)==PresentationRole::Dial&&fanout.Count()==1&&fanout.ReservedBytes()==64&&fanout.Healthy(52)&&!fanout.HasDelivery(51);
    // The second child has consumed its first frame and waits for revocation.
    // Publish again after the first host exited; its own slot remains usable.
    ready=0;fanout.Publish(source,[&](uint32_t gen,BackdropTransfer result)noexcept{if(gen==52&&result==BackdropTransfer::Ready)++ready;});
    fanout.RevokeAll();if(!leases.RevokeAll())return false;
    const bool quarantined=fanout.Count()==1&&fanout.ReservedBytes()==64&&!fanout.Healthy(52);
    if(!b.Exited()||!fanout.ObserveExit(52)||!ObserveRoleExit(owner,leases,PresentationRole::Dial,b.pid))return false;
    registry.Find(b.pid)->active=false;
    const bool registryCleared=registry.EraseExited(b.pid,52)&&registry.Empty()&&!registry.AnyActive()&&!registry.UsesMonitor(monitor)&&registry.CheckPrivacy();
    std::printf("registry: identity=%d privacyLatch=%d held=%d exactExit=%d cleared=%d\n",registered,privacyLatched,heldRegistry,exactRegistryExit,registryCleared);
    const bool rolesCleared=leases.Confirmed()&&!leases.SoleHeldRole()&&!leases.MatchRole(a.token,a.pid)&&!leases.ObserveExitNotice(static_cast<WPARAM>(PresentationRole::Ball),a.pid);
    std::printf("role leases: identity=%d revokeIsolation=%d cleared=%d\n",roleIdentity,roleRevoke,rolesCleared);
    return roleIdentity&&roleRevoke&&rolesCleared&&registered&&privacyLatched&&heldRegistry&&exactRegistryExit&&registryCleared&&bothHeld&&isolated&&reclaimed&&ready==1&&quarantined&&fanout.Empty()&&fanout.ReservedBytes()==0;
}
int wmain(int argc,wchar_t** argv){
    if(argc==4&&std::wstring_view(argv[1])==L"--consumer")return Child(reinterpret_cast<HANDLE>(UINT_PTR(_wcstoui64(argv[2],nullptr,10))),reinterpret_cast<HANDLE>(UINT_PTR(_wcstoui64(argv[3],nullptr,10))));
    int failures=0;
    auto check=[&](bool pass,const char* name){std::printf("%s %s\n",pass?"PASS":"FAIL",name);if(!pass)++failures;};
    winrt::com_ptr<ID3D11Device> device;winrt::com_ptr<ID3D11DeviceContext> context;
    if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,device.put(),nullptr,context.put())))return 1;
    SharedBackdropSlot slot;auto local=slot.Begin(device.get(),context.get(),4,4,41);
    if(!local)return 1;
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    HANDLE rp{},wp{};if(!CreatePipe(&rp,&wp,&sa,0))return 1;
    winrt::handle reader{rp},writer{wp},ack{CreateEventW(&sa,FALSE,FALSE,nullptr)};
    if(!ack)return 1;
    if(!SetHandleInformation(wp,HANDLE_FLAG_INHERIT,0))return 1;
    wchar_t exe[32768]{};DWORD len=GetModuleFileNameW(nullptr,exe,32768);
    if(!len||len>=32768)return 1;
    std::wstring command=L"\""+std::wstring(exe)+L"\" --consumer "+std::to_wstring(UINT_PTR(rp))+L" "+std::to_wstring(UINT_PTR(ack.get()));
    // Only the bootstrap pipe is inherited. GPU and events are duplicated later.
    SIZE_T size{};InitializeProcThreadAttributeList(nullptr,1,0,&size);
    std::vector<BYTE> storage(size);auto attrs=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if(!InitializeProcThreadAttributeList(attrs,1,0,&size))return 1;
    struct Cleanup{LPPROC_THREAD_ATTRIBUTE_LIST p;~Cleanup(){DeleteProcThreadAttributeList(p);}} cleanup{attrs};
    HANDLE inherited[]{rp,ack.get()};
    if(!UpdateProcThreadAttribute(attrs,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,inherited,sizeof(inherited),nullptr,nullptr))return 1;
    STARTUPINFOEXW startup{};startup.StartupInfo.cb=sizeof(startup);startup.lpAttributeList=attrs;
    PROCESS_INFORMATION pi{};
    if(!CreateProcessW(exe,command.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&startup.StartupInfo,&pi))return 1;
    winrt::handle process{pi.hProcess},thread{pi.hThread};reader.close();
    HWND owner=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,nullptr,nullptr);
    if(!owner){writer.close();return 1;}
    struct WindowCleanup{HWND h;~WindowCleanup(){DestroyWindow(h);}} window{owner};
    touchtoys::app::PresentationLease lease;
    auto token=lease.Acquire(owner,pi.dwProcessId);
    if(!token){writer.close();return 1;}
    auto exact=lease.BackdropProcess(*token,pi.dwProcessId);
    check(bool(exact)&&!lease.BackdropProcess(GUID{},pi.dwProcessId)&&!lease.BackdropProcess(*token,pi.dwProcessId+1),"presentation lease exact retained object authorization");
    SharedBackdropDelivery delivery;
    check(!delivery.Begin(GetCurrentProcess(),GetCurrentProcessId(),41),"reject self as consumer");
    check(!delivery.Begin(process.get(),pi.dwProcessId+1,41),"reject mismatched retained process");
    check(delivery.Begin(exact.get(),pi.dwProcessId,41)&&delivery.Live(41)&&!delivery.Live(42),"retain exact consumer process and generation");
    auto stale=*local;stale.descriptor.generation=42;
    check(!delivery.Offer(stale),"reject stale offer");
    auto offer=delivery.Offer(*local);
    if(!offer){writer.close();return 1;}
    check(!delivery.Offer(*local),"refuse duplicate remote handles");
    check(delivery.Notify(41,BackdropTransfer::Busy),"busy publication does not signal");
    DWORD sent{};
    if(!WriteFile(writer.get(),&*offer,sizeof(*offer),&sent,nullptr)||sent!=sizeof(*offer)){writer.close();return 1;}
    writer.close();
    check(WaitForSingleObject(ack.get(),5000)==WAIT_OBJECT_0,"busy publication leaves frame and revoke events unsignalled");
    check(!delivery.ObserveExit()&&delivery.Held(),"live consumer prevents release");
    std::array<uint32_t,16> pixels{};pixels.fill(0xff2468ac);
    D3D11_TEXTURE2D_DESC d{};d.Width=4;d.Height=4;d.MipLevels=1;d.ArraySize=1;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count=1;d.Usage=D3D11_USAGE_DEFAULT;
    D3D11_SUBRESOURCE_DATA data{pixels.data(),16,0};
    winrt::com_ptr<ID3D11Texture2D> source;
    if(FAILED(device->CreateTexture2D(&d,&data,source.put())))return 1;
    check(!delivery.Notify(42,BackdropTransfer::Ready),"wrong generation cannot notify");
    check(delivery.Notify(41,slot.Publish(source.get())),"publish and signal cross-process frame");
    check(WaitForSingleObject(ack.get(),5000)==WAIT_OBJECT_0,"child consumed and verified GPU pixels");
    check(lease.Revoke()&&!lease.BackdropProcess(*token,pi.dwProcessId),"revoked presentation lease refuses new handles");
    check(delivery.Revoke()&&!delivery.Live(41)&&!delivery.Notify(41,BackdropTransfer::Ready),"revocation stops publication");
    check(!delivery.ObserveExit()||WaitForSingleObject(process.get(),0)==WAIT_OBJECT_0,"release requires actual process exit");
    bool exited=WaitForSingleObject(process.get(),5000)==WAIT_OBJECT_0;DWORD code=99;
    if(exited)GetExitCodeProcess(process.get(),&code);
    std::printf("child exit: %lu\n",static_cast<unsigned long>(code));
    check(exited&&code==0,"independent process exact pixel and wait-only events verified");
    check(delivery.ObserveExit()&&!delivery.Held()&&slot.End(41)&&lease.ObserveExit(),"confirmed exit releases delivery and slot");
    check(TestRemoteFanout(owner,device.get(),context.get(),source.get()),"two independent remote consumers exact pixels, independent revoke and exit quarantine");
    return failures?1:0;
}
