#include "render_host.h"
#include "../app/ball_shared_admission.h"
#include <array>
#include <cstdio>
using namespace touchtoys::render;

int main(){
    int failures=0;
    auto check=[&](bool pass,const char* name){std::printf("%s %s\n",pass?"PASS":"FAIL",name);if(!pass)++failures;};
    check(SharedBackdropDescriptor{1920,1080,1,{}}.Valid()&&SharedBackdropDescriptor{3840,2160,2,{}}.Valid(),"bounded backdrop descriptors");
    check(!SharedBackdropDescriptor{0,1080,1,{}}.Valid()&&!SharedBackdropDescriptor{8192,8192,1,{}}.Valid()&&!SharedBackdropDescriptor{1,1,0,{}}.Valid(),"invalid dimensions and generation refused");
    winrt::com_ptr<ID3D11Device> producerDevice,consumerDevice;
    winrt::com_ptr<ID3D11DeviceContext> producerContext,consumerContext;
    HRESULT hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,producerDevice.put(),nullptr,producerContext.put());
    if(FAILED(hr)){std::printf("FAIL hardware D3D11 device: %08lx\n",static_cast<unsigned long>(hr));return 1;}
    auto dxgi=producerDevice.as<IDXGIDevice>();winrt::com_ptr<IDXGIAdapter> adapter;
    if(FAILED(dxgi->GetAdapter(adapter.put())))return 1;
    hr=D3D11CreateDevice(adapter.get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,consumerDevice.put(),nullptr,consumerContext.put());
    if(FAILED(hr)){std::printf("FAIL second device: %08lx\n",static_cast<unsigned long>(hr));return 1;}
    check(!SharedBackdropProducer::Create(producerDevice.get(),consumerContext.get(),4,4,1),"producer rejects foreign context");
    auto producer=SharedBackdropProducer::Create(producerDevice.get(),producerContext.get(),4,4,7);
    if(!producer){std::printf("FAIL anonymous shared texture creation\n");return 1;}
    const auto descriptor=producer->Descriptor();
    check(descriptor.generation==7&&producer->LocalHandle()!=nullptr,"anonymous handle and generation");
    check(!SharedBackdropConsumer::Open(consumerDevice.get(),producer->LocalHandle(),descriptor,8),"stale generation refused");
    auto wrong=descriptor;wrong.adapter.LowPart^=1;
    check(!SharedBackdropConsumer::Open(consumerDevice.get(),producer->LocalHandle(),wrong,7),"adapter mismatch refused");
    wrong=descriptor;wrong.width=3;
    check(!SharedBackdropConsumer::Open(consumerDevice.get(),producer->LocalHandle(),wrong,7),"texture descriptor mismatch refused");
    auto consumer=SharedBackdropConsumer::Open(consumerDevice.get(),producer->LocalHandle(),descriptor,7);
    if(!consumer){std::printf("FAIL shared resource open on second device\n");return 1;}
    check(consumer->Read(7,[](auto*){return true;})==BackdropTransfer::Busy,"consumer never reads unpublished frame");
    std::array<uint32_t,16> pixels{};pixels.fill(0xff123456);
    D3D11_TEXTURE2D_DESC t{};t.Width=4;t.Height=4;t.MipLevels=1;t.ArraySize=1;t.Format=DXGI_FORMAT_B8G8R8A8_UNORM;t.SampleDesc.Count=1;t.Usage=D3D11_USAGE_DEFAULT;
    D3D11_SUBRESOURCE_DATA init{pixels.data(),16,0};
    winrt::com_ptr<ID3D11Texture2D> source,staging;
    if(FAILED(producerDevice->CreateTexture2D(&t,&init,source.put())))return 1;
    t.Usage=D3D11_USAGE_STAGING;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    if(FAILED(consumerDevice->CreateTexture2D(&t,nullptr,staging.put())))return 1;
    check(producer->Publish(nullptr)==BackdropTransfer::Fault&&producer->Publish(staging.get())==BackdropTransfer::Fault,"invalid or foreign source rejected");
    check(producer->Publish(source.get())==BackdropTransfer::Ready,"producer publishes real GPU texture");
    check(producer->Publish(source.get())==BackdropTransfer::Busy,"producer drops frame while consumer owns pending slot");
    check(consumer->Read(8,[](auto*){return true;})==BackdropTransfer::Fault,"stale read denied");
    auto read=[&](ID3D11Texture2D* frame){consumerContext->CopyResource(staging.get(),frame);return true;};
    check(consumer->Read(7,read)==BackdropTransfer::Ready,"second device consumes shared frame");
    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr=consumerContext->Map(staging.get(),0,D3D11_MAP_READ,0,&mapped);
    bool match=SUCCEEDED(hr);
    if(match){for(unsigned y=0;y<4;++y){auto row=reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(mapped.pData)+y*mapped.RowPitch);for(unsigned x=0;x<4;++x)match&=row[x]==pixels[y*4+x];}consumerContext->Unmap(staging.get(),0);}
    check(match,"real GPU pixel transfer exact BGRA");
    check(consumer->Read(7,read)==BackdropTransfer::Busy,"consumed frame cannot replay");
    check(producer->Publish(source.get())==BackdropTransfer::Ready,"producer reacquires after consumption");
    check(consumer->Read(7,[](auto*){return false;})==BackdropTransfer::Fault&&!consumer->Healthy(),"failed copy poisons reader");
    check(producer->Publish(source.get())==BackdropTransfer::Ready,"failed reader released keyed mutex");
    consumer.reset();producer.reset();
    SharedBackdropSlot slot;
    check(!slot.Active()&&slot.Publish(source.get())==BackdropTransfer::Busy,"idle monitor slot does not allocate or publish");
    auto offer=slot.Begin(producerDevice.get(),producerContext.get(),4,4,9);
    check(offer&&slot.Healthy(9)&&!slot.Healthy(8)&&!slot.Begin(producerDevice.get(),producerContext.get(),4,4,10),"one channel per monitor and exact generation");
    check(!slot.End(8)&&slot.Healthy(9),"stale close cannot release current slot");
    check(slot.Publish(nullptr)==BackdropTransfer::Fault&&!slot.Healthy(9)&&slot.Active(),"bad frame invalidates slot and prevents replacement");
    check(!slot.Begin(producerDevice.get(),producerContext.get(),4,4,10)&&slot.End(9)&&!slot.Active(),"faulted slot must be explicitly ended");
    check(bool(slot.Begin(producerDevice.get(),producerContext.get(),4,4,10))&&slot.End(10)&&!slot.Active(),"new generation after confirmed close");
    SharedLayoutTransition disabled;
    check(!disabled.Pause({1,2,100},50),"ordinary shared demand cannot pause layout");
    SharedLayoutTransition layout(5);
    check(!layout.Pause({4,5,100},50)&&!layout.Pause({5,7,100},50)&&!layout.Pause({5,6,50},50),"layout pause requires exact sequential generation and deadline");
    SharedLayoutTicket ticket{5,6,100};
    check(layout.Pause(ticket,50)&&layout.Paused()&&layout.Pause(ticket,51),"same release ticket pause idempotent");
    check(!layout.Pause({5,6,101},51)&&!layout.ConfirmReleased(ticket,51,false)&&!layout.CanResume(6,51),"changed ticket and live old windows prevent resume");
    check(layout.ConfirmReleased(ticket,52,true)&&!layout.ConfirmReleased(ticket,52,true),"exact released acknowledgement once");
    check(!layout.Resume(7,53)&&!layout.Resume(6,100)&&layout.Resume(6,53)&&layout.Active()&&layout.Layout()==6,"resume exact next layout within deadline");
    check(!layout.Pause(ticket,54)&&layout.Pause({6,7,200},54)&&!layout.Valid(200),"stale ticket denied and suspended deadline enforced");
    layout.Revoke();check(!layout.Valid(55)&&!layout.Resume(7,55)&&!layout.Pause({6,7,200},55),"revoked transition terminal");
    auto transitionOffer=slot.Begin(producerDevice.get(),producerContext.get(),4,4,12);
    if(!transitionOffer)return 1;
    auto transitionConsumer=SharedBackdropConsumer::Open(consumerDevice.get(),transitionOffer->handle,transitionOffer->descriptor,12);
    if(!transitionConsumer)return 1;
    check(slot.Publish(source.get())==BackdropTransfer::Ready,"layout transition old frame published");
    check(!slot.Pause(11)&&slot.Pause(12)&&slot.Paused()&&slot.Healthy(12),"pause exact channel generation");
    check(!slot.Pause(12)&&!slot.Begin(producerDevice.get(),producerContext.get(),4,4,13),"paused channel cannot be reoffered");
    check(slot.Publish(source.get())==BackdropTransfer::Busy,"paused producer never publishes");
    check(!slot.Resume(12)&&slot.Paused(),"resume rejects outstanding old frame");
    check(transitionConsumer->Read(12,[](auto*){return true;})==BackdropTransfer::Ready,"discard pending old frame without ROI copy");
    check(!slot.Resume(11)&&slot.Paused()&&slot.Resume(12)&&!slot.Paused(),"same channel resumes only when empty");
    check(transitionConsumer->Read(12,[](auto*){return true;})==BackdropTransfer::Busy,"no stale frame after resume");
    check(slot.Publish(source.get())==BackdropTransfer::Ready&&transitionConsumer->Read(12,[](auto*){return true;})==BackdropTransfer::Ready,"same GPU resource and consumer after transition");
    transitionConsumer.reset();
    check(slot.Pause(12)&&slot.End(12)&&!slot.Active()&&!slot.Paused(),"terminal close of paused channel");
    SharedBackdropFanout fanout;
    auto fa=fanout.Begin(producerDevice.get(),producerContext.get(),4,4,21);
    auto fb=fanout.Begin(producerDevice.get(),producerContext.get(),4,4,22);
    if(!fa||!fb)return 1;
    auto ca=SharedBackdropConsumer::Open(consumerDevice.get(),fa->handle,fa->descriptor,21);
    auto cb=SharedBackdropConsumer::Open(consumerDevice.get(),fb->handle,fb->descriptor,22);
    if(!ca||!cb)return 1;
    check(fanout.Count()==2&&fanout.ReservedBytes()==128&&!fanout.Begin(producerDevice.get(),producerContext.get(),4,4,21),"fanout distinct channels and bounded bytes");
    std::map<uint32_t,BackdropTransfer> results;
    auto dispatch=[&]{results.clear();fanout.Publish(source.get(),[&](auto gen,auto result){results[gen]=result;});};
    dispatch();
    check(results[21]==BackdropTransfer::Ready&&results[22]==BackdropTransfer::Ready,"one source publishes to two independent GPU slots");
    check(cb->Read(22,read)==BackdropTransfer::Ready,"second consumer reads while first is stalled");
    dispatch();
    check(results[21]==BackdropTransfer::Busy&&results[22]==BackdropTransfer::Ready&&cb->Read(22,read)==BackdropTransfer::Ready,"slow consumer drops independently without blocking fast consumer");
    check(fanout.Pause(21)&&!fanout.Resume(21)&&ca->Read(21,read)==BackdropTransfer::Ready&&fanout.Resume(21),"pause and resume only selected channel");
    check(fanout.End(21)&&!fanout.Healthy(21)&&fanout.Healthy(22)&&fanout.Count()==1,"ending first channel preserves second");
    ca.reset();
    dispatch();check(results.size()==1&&results[22]==BackdropTransfer::Ready&&cb->Read(22,read)==BackdropTransfer::Ready,"remaining channel continues after independent close");
    auto fc=fanout.Begin(producerDevice.get(),producerContext.get(),4,4,23);
    auto fd=fanout.Begin(producerDevice.get(),producerContext.get(),4,4,24);
    auto fe=fanout.Begin(producerDevice.get(),producerContext.get(),4,4,25);
    auto ff=fanout.Begin(producerDevice.get(),producerContext.get(),4,4,26);
    check(fc&&fd&&fe&&ff&&fanout.Count()==SharedBackdropFanout::MaxChannels&&!fanout.Begin(producerDevice.get(),producerContext.get(),4,4,27),"five channel cap");
    check(!fanout.End(99)&&fanout.Count()==5,"stale close cannot release other channels");
    fanout.RevokeAll();cb.reset();
    check(fanout.Empty()&&fanout.ReservedBytes()==0,"local fanout terminal release");
    check(!fanout.Begin(producerDevice.get(),producerContext.get(),8192,8192,28)&&fanout.Empty(),"oversized resource refused without reservation");
    check(!CurrentBackdrop({},BackdropGeometry{0,0,20,20}),"no current ROI before first frame");
    std::optional<BackdropGeometry> copied=BackdropGeometry{-500,20,100,60};
    check(CurrentBackdrop(copied,{-500,20,100,60}),"exact ROI valid on negative monitor coordinates");
    check(!CurrentBackdrop(copied,{-499,20,100,60})&&!CurrentBackdrop(copied,{-500,20,120,60}),"move and resize invalidate old ROI");
    check(!CurrentBackdrop(copied,{-500,20,0,60}),"invalid client geometry refused");
    // Real monitor descriptor, synthetic GPU texture only. Never start WGC
    // or display an HWND; two independently opened devices consume two ROIs.
    const auto monitor=MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(MONITORINFO)};
    if(!monitor||!GetMonitorInfoW(monitor,&mi))return 1;
    const auto mw=uint32_t(mi.rcMonitor.right-mi.rcMonitor.left),mh=uint32_t(mi.rcMonitor.bottom-mi.rcMonitor.top);
    // Observe actual context binding across final pool-owner retirement.
    // A borrowed COM context lets the test inspect state after pool release.
    {
        GpuPool retirementPool;
        auto gpu=retirementPool.Acquire(monitor);
        auto second=retirementPool.Acquire(monitor);
        auto context=gpu->context;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=4;desc.Height=4;desc.MipLevels=1;desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.SampleDesc.Count=1;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET;desc.Usage=D3D11_USAGE_DEFAULT;
        winrt::com_ptr<ID3D11Texture2D> texture;
        winrt::com_ptr<ID3D11RenderTargetView> view;
        if(FAILED(gpu->device->CreateTexture2D(&desc,nullptr,texture.put()))||
            FAILED(gpu->device->CreateRenderTargetView(texture.get(),nullptr,view.put())))return 1;
        auto* raw=view.get();context->OMSetRenderTargets(1,&raw,nullptr);
        std::weak_ptr<atrium::Gpu> identity=gpu;
        gpu.reset();
        winrt::com_ptr<ID3D11RenderTargetView> bound;
        context->OMGetRenderTargets(1,bound.put(),nullptr);
        check(!identity.expired()&&bound.get()==view.get(),"GPU retirement preserves other active holder state");
        bound=nullptr;view=nullptr;texture=nullptr;
        second.reset();retirementPool.PruneExpired();
        context->OMGetRenderTargets(1,bound.put(),nullptr);
        check(identity.expired()&&retirementPool.Empty()&&!bound,"GPU final pool holder clears context and retires");
        context=nullptr;
    }
    GpuPool producerPool,consumerPool;
    auto pg=producerPool.Acquire(monitor);
    auto monitorProducer=SharedBackdropProducer::Create(pg->device.get(),pg->context.get(),mw,mh,11);
    if(!monitorProducer){std::printf("FAIL monitor-sized synthetic GPU resource\n");return 1;}
    auto md=monitorProducer->Descriptor();
    SharedBackdropInputs inputs(consumerPool);
    check(!inputs.Install(monitor,md,monitorProducer->LocalHandle(),10),"monitor consumer rejects stale offer");
    auto clipped=md;clipped.width--;
    check(!inputs.Install(monitor,clipped,monitorProducer->LocalHandle(),11),"monitor consumer rejects incompatible dimensions");
    check(inputs.Install(monitor,md,monitorProducer->LocalHandle(),11)&&inputs.Healthy(monitor),"install exact monitor consumer");
    check(!inputs.Install(monitor,md,monitorProducer->LocalHandle(),11),"duplicate monitor consumer denied");
    auto cg=inputs.Device(monitor);
    check(cg&&cg==inputs.Device(monitor)&&cg->device.get()!=pg->device.get(),"surfaces reuse same consumer device");
    if(!cg)return 1;
    D3D11_TEXTURE2D_DESC full{};
    full.Width=mw;full.Height=mh;full.MipLevels=1;full.ArraySize=1;full.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    full.SampleDesc.Count=1;full.Usage=D3D11_USAGE_DEFAULT;full.BindFlags=D3D11_BIND_RENDER_TARGET;
    winrt::com_ptr<ID3D11Texture2D> synthetic;winrt::com_ptr<ID3D11RenderTargetView> target;
    if(FAILED(pg->device->CreateTexture2D(&full,nullptr,synthetic.put()))||FAILED(pg->device->CreateRenderTargetView(synthetic.get(),nullptr,target.put())))return 1;
    const float red[4]{1,0,0,1};pg->context->ClearRenderTargetView(target.get(),red);
    {
        bool releaseFault=false;
        bool wrongOwnerRejected=false;
        try{atrium::GlassRenderer wrongOutput(*pg,nullptr,64,64,true,false,false,atrium::GlassResourceMode::Direct,&releaseFault);}
        catch(const std::invalid_argument&){wrongOwnerRejected=true;}
        check(wrongOwnerRejected,"HWND mode requires an explicit HWND");
        {
            atrium::GlassRenderer external(*pg,nullptr,64,64,true,false,false,atrium::GlassResourceMode::Direct,&releaseFault,atrium::GlassOutput::ExternalComposition);
            DXGI_SWAP_CHAIN_DESC1 desc{};
            auto chain=external.ExternalSwapChain();
            check(chain&&SUCCEEDED(chain->GetDesc1(&desc))&&desc.Width==64&&desc.Height==64&&desc.AlphaMode==DXGI_ALPHA_MODE_PREMULTIPLIED,
                "external compositor receives premultiplied GPU swap chain without HWND");
            external.Pop(true,32,32); // native animation is deliberately a no-op for external ownership
            external.UpdateBackdrop(synthetic.get(),64,64);
            auto params=MakeGlassParams(ResolveGlassStyle(GlassMaterial::Liquid),64,64,96);
            check(external.HasBackdrop()&&external.Ready()&&external.Present(params,{})&&external.HasPresented()&&external.LastPresentDrewGlass(),
                "external output renders actual Atrium shader with synthetic pixels");
        }
        check(!releaseFault,"external renderer releases without owning a DComp target");
    }
    check(monitorProducer->Publish(synthetic.get())==BackdropTransfer::Ready,"publish monitor-sized synthetic frame");
    D3D11_TEXTURE2D_DESC roi{};roi.Width=4;roi.Height=4;roi.MipLevels=1;roi.ArraySize=1;roi.Format=full.Format;roi.SampleDesc.Count=1;roi.Usage=D3D11_USAGE_STAGING;roi.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    winrt::com_ptr<ID3D11Texture2D> first,last;
    if(FAILED(cg->device->CreateTexture2D(&roi,nullptr,first.put()))||FAILED(cg->device->CreateTexture2D(&roi,nullptr,last.put())))return 1;
    check(inputs.Dispatch(monitor,[&](ID3D11Texture2D* frame){
        D3D11_BOX a{0,0,0,4,4,1},b{mw-4,mh-4,0,mw,mh,1};
        cg->context->CopySubresourceRegion(first.get(),0,0,0,0,frame,0,&a);
        cg->context->CopySubresourceRegion(last.get(),0,0,0,0,frame,0,&b);return true;
    })==BackdropTransfer::Ready,"one acquired frame fans out two GPU ROIs");
    auto redRoi=[&](ID3D11Texture2D* texture){
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(cg->context->Map(texture,0,D3D11_MAP_READ,0,&m)))return false;
        bool ok=true;
        for(unsigned y=0;y<4;++y){auto row=reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(m.pData)+y*m.RowPitch);for(unsigned x=0;x<4;++x)ok&=row[x]==0xffff0000;}
        cg->context->Unmap(texture,0);return ok;
    };
    check(redRoi(first.get())&&redRoi(last.get()),"both GPU ROIs match synthetic pixel color");
    check(inputs.Dispatch(monitor,[](auto*){return true;})==BackdropTransfer::Busy,"no duplicate frame consumption");
    check(!inputs.End(monitor,10)&&inputs.Healthy(monitor),"wrong generation cannot close monitor input");
    first=nullptr;last=nullptr;cg.reset();
    check(inputs.End(monitor,11)&&inputs.Empty()&&consumerPool.Empty(),"exact close releases consumer device pool");
    inputs.Terminal();
    check(!inputs.Install(monitor,md,monitorProducer->LocalHandle(),11),"terminal consumer cannot reopen");
    winrt::handle event{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    if(!event)return 1;
    RenderHost sharedHost(event.get(),BackdropMode::SharedOnly),localHost(event.get());
    check(sharedHost.SharedOnly()&&!sharedHost.ReserveExternalCapture(GetCurrentProcessId(),false),"consumer-only host denies capture reservation");
    check(!localHost.InstallSharedBackdrop(monitor,md,monitorProducer->LocalHandle(),11),"local host denies shared input mode");
    check(sharedHost.InstallSharedBackdrop(monitor,md,monitorProducer->LocalHandle(),11)&&!sharedHost.Quiescent()&&sharedHost.Render().empty(),"shared host retains explicit input without starting capture");
    check(sharedHost.EndSharedBackdrop(monitor,11)&&sharedHost.Quiescent(),"shared host exact release confirmed");
    auto& drain=sharedHost.BeginTerminalCapture(100);
    check(drain.Status()==touchtoys::app::DrainStatus::Drained&&sharedHost.TerminalQuiescent()&&drain.ReleaseEvent(),"shared host terminal drain");
    check(!sharedHost.InstallSharedBackdrop(monitor,md,monitorProducer->LocalHandle(),11),"terminal shared host denies offers");
    auto n1=SharedDemandNode{reinterpret_cast<HWND>(UINT_PTR(1)),11};
    auto n2=SharedDemandNode{reinterpret_cast<HWND>(UINT_PTR(2)),12};
    check(SameDemandInventory({n1,n2},{n2,n1}),"exact inventory order independent");
    check(!SameDemandInventory({n1,n2},{n1,n1}),"duplicate actual window denied");
    check(!SameDemandInventory({n1,n1},{n1,n1}),"duplicate expected window denied");
    check(!SameDemandInventory({n1},{SharedDemandNode{n1.hwnd,12}}),"changed owner thread denied");
    check(!SameDemandInventory({n1},{n1,n2})&&!SameDemandInventory({},{}),"extra or empty inventory denied");
    std::vector<SharedDemandNode> maximum;
    for(unsigned i=1;i<=129;++i)maximum.push_back({reinterpret_cast<HWND>(UINT_PTR(i)),i+10});
    auto reordered=maximum;std::reverse(reordered.begin(),reordered.end());
    check(SameDemandInventory(maximum,reordered),"maximum 129-node reordered inventory");
    reordered[0].thread++;check(!SameDemandInventory(maximum,reordered),"maximum inventory changed thread rejected");
    reordered=maximum;reordered[128].hwnd=reordered[0].hwnd;
    check(!SameDemandInventory(reordered,reordered),"same HWND with different thread rejected");
    maximum.push_back({reinterpret_cast<HWND>(UINT_PTR(130)),140});
    check(!SameDemandInventory(maximum,maximum),"oversized inventory rejected");
    SharedDemandMonitor dm{monitor,mi.rcMonitor};
    check(dm.Current(),"exact live monitor bounds");
    auto changed=dm;changed.rect.left++;
    check(!changed.Current(),"changed monitor topology denied");
    check(!DemandWindowExcluded(GetCurrentProcessId(),n1,dm,true),"invalid window denied");
    auto invalidDemand=std::make_unique<SharedBackdropDemand>(GetCurrentProcessId(),1,dm,std::vector<SharedDemandNode>{n1},[](){return std::optional<std::vector<SharedDemandNode>>{};},[](){return false;},nullptr);
    check(!localHost.BeginSharedDemand(std::move(invalidDemand))&&localHost.Quiescent(),"invalid demand starts no capture");
    check(localHost.ObserveSharedDemandExit(GetCurrentProcessId()),"idle demand exit is harmless");
    using namespace touchtoys::app;
    constexpr wchar_t exactClass[]=L"TouchToys.Ball.Presentation.0123456789abcdef0123456789abcdef";
    check(ExactBallSharedNames(exactClass,BallSharedTitle),"exact original Ball class and title");
    check(!ExactBallSharedNames(L"TouchToys.Ball.Presentation.fake",BallSharedTitle)&&!ExactBallSharedNames(exactClass,L"other"),"malformed Ball names denied");
    check(!ExactBallSharedClass(L"TouchToys.Ball.Presentation.0123456789ABCDEF0123456789abcdef"),"noncanonical class suffix denied");
    check(!VerifiedHybridBackdropProcess(GetCurrentProcess()),"unpackaged test image denied desktop export");
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=exactClass;
    if(!RegisterClassW(&wc))return 1;
    struct ClassCleanup{WNDCLASSW& c;~ClassCleanup(){UnregisterClassW(c.lpszClassName,c.hInstance);}} cleanup{wc};
    const POINT anchor{mi.rcMonitor.left+64,mi.rcMonitor.top+64};
    HWND hidden=CreateWindowExW(WS_EX_TOOLWINDOW,exactClass,BallSharedTitle.data(),WS_POPUP,anchor.x-32,anchor.y-32,64,64,nullptr,nullptr,wc.hInstance,nullptr);
    if(!hidden)return 1;
    struct WindowCleanup{HWND h;~WindowCleanup(){if(h)DestroyWindow(h);}} window{hidden};
    check(!EnumerateBallSharedNodes(GetCurrentProcessId()),"unprepared hidden Ball denied");
    if(!SetPropW(hidden,BallSharedPreparedProperty,reinterpret_cast<HANDLE>(UINT_PTR(1))))return 1;
    auto actual=EnumerateBallSharedNodes(GetCurrentProcessId());
    check(actual&&actual->size()==1&&actual->front().hwnd==hidden&&actual->front().thread==GetCurrentThreadId(),"independent hidden Ball inventory");
    check(!BallSharedInitialGeometry(hidden,anchor,dm),"missing hit region refused");
    auto rgn=CreateEllipticRgn(0,0,64,64);
    if(!rgn)return 1;
    if(!SetWindowRgn(hidden,rgn,FALSE)){DeleteObject(rgn);return 1;}
    check(BallSharedInitialGeometry(hidden,anchor,dm)&&!BallSharedInitialGeometry(hidden,POINT{anchor.x+128,anchor.y},dm),"exact monitor geometry and native anchor");
    check(!DemandWindowExcluded(GetCurrentProcessId(),actual->front(),dm,true),"unexcluded Ball denied");
    HWND duplicate=CreateWindowExW(WS_EX_TOOLWINDOW,exactClass,BallSharedTitle.data(),WS_POPUP,anchor.x-32,anchor.y-32,64,64,nullptr,nullptr,wc.hInstance,nullptr);
    if(!duplicate)return 1;
    SetPropW(duplicate,BallSharedPreparedProperty,reinterpret_cast<HANDLE>(UINT_PTR(1)));
    check(!EnumerateBallSharedNodes(GetCurrentProcessId()),"duplicate Ball HWND denied");
    DestroyWindow(duplicate);
    RemovePropW(hidden,BallSharedPreparedProperty);
    check(!EnumerateBallSharedNodes(GetCurrentProcessId()),"removed preparation marker revokes inventory");
    constexpr wchar_t dialClass[]=L"TouchToys.VirtualDial.0123456789abcdef0123456789abcdef";
    constexpr wchar_t padClass[]=L"TouchToys.Touchpad.0123456789abcdef0123456789abcdef";
    check(ExactSingleSharedNames(dialClass,SharedTitle(SingleSharedRole::Dial),SingleSharedRole::Dial),"exact Dial shared names");
    check(ExactSingleSharedNames(padClass,SharedTitle(SingleSharedRole::Pad),SingleSharedRole::Pad),"exact Pad shared names");
    check(!ExactSingleSharedNames(dialClass,SharedTitle(SingleSharedRole::Pad),SingleSharedRole::Dial)&&!ExactSingleSharedNames(padClass,SharedTitle(SingleSharedRole::Pad),SingleSharedRole::Ball),"cross-role shared names denied");
    DestroyWindow(window.h);window.h=nullptr;
    for(auto role:{SingleSharedRole::Dial,SingleSharedRole::Pad}){
        WNDCLASSW other=wc;other.lpszClassName=role==SingleSharedRole::Dial?dialClass:padClass;
        if(!RegisterClassW(&other))return 1;
        ClassCleanup cleanupOther{other};
        const bool pad=role==SingleSharedRole::Pad;
        HWND node=CreateWindowExW(WS_EX_TOOLWINDOW,other.lpszClassName,SharedTitle(role).data(),WS_POPUP,anchor.x,anchor.y,64,pad?48:64,nullptr,nullptr,other.hInstance,nullptr);
        if(!node)return 1;
        WindowCleanup otherWindow{node};
        if(!SetPropW(node,SharedPreparedMarker(role),reinterpret_cast<HANDLE>(UINT_PTR(1))))return 1;
        auto actualRole=EnumerateSingleSharedNodes(GetCurrentProcessId(),role);
        check(actualRole&&actualRole->size()==1&&actualRole->front().hwnd==node&&!EnumerateBallSharedNodes(GetCurrentProcessId()),"single-role hidden inventory rejects cross-role");
        auto hitRegion=CreateRectRgn(0,0,64,pad?48:64);
        if(!hitRegion||!SetWindowRgn(node,hitRegion,FALSE)){if(hitRegion)DeleteObject(hitRegion);return 1;}
        check(SingleSharedInitialGeometry(node,anchor,dm,role),"single-role native anchor and canvas");
        check(!SingleSharedInitialGeometry(node,POINT{anchor.x-1,anchor.y},dm,role),"single-role wrong anchor denied");
        if(pad)check(!SingleSharedInitialGeometry(node,anchor,dm,SingleSharedRole::Dial),"rectangular Pad cannot pass Dial geometry");
        RemovePropW(node,SharedPreparedMarker(role));
        SetPropW(node,BallSharedPreparedProperty,reinterpret_cast<HANDLE>(UINT_PTR(1)));
        check(!EnumerateSingleSharedNodes(GetCurrentProcessId(),role),"wrong component preparation marker refused");
    }
    std::printf("SharedBackdrop failures: %d\n",failures);return failures?1:0;
}
