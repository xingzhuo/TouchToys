using System.Diagnostics;
using System.Runtime.InteropServices;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Windowing;
using Windows.Graphics;

namespace TouchToys.DwmSingleHwndFixture;

internal static partial class Program
{
    private static partial class Probe
    {
        internal static bool CompareMask, NoRedraw, RenderCadence,GpuMask,VectorMask;
        [StructLayout(LayoutKind.Sequential)] struct QueueOptions{public uint Size,Thread,Apartment;}
        [DllImport("CoreMessaging.dll")] static extern int CreateDispatcherQueueController(QueueOptions options,out nint controller);
        [DllImport("GpuMaskFixture.dll")] static extern int GpuVectorCreate(nint hwnd,int radius,uint color,out nint state);
        [DllImport("GpuMaskFixture.dll")] static extern int GpuVectorUpdate(nint state,RECT a,RECT b);
        [DllImport("GpuMaskFixture.dll")] static extern int GpuVectorDestroy(nint state);
        [DllImport("GpuMaskFixture.dll")] static extern int GpuMaskCreate(nint hwnd,int radius,uint color,out nint state);
        [DllImport("GpuMaskFixture.dll")] static extern int GpuMaskUpdate(nint state,RECT a,RECT b);
        [DllImport("GpuMaskFixture.dll")] static extern int GpuMaskDestroy(nint state);
        [StructLayout(LayoutKind.Sequential)] struct RAW {public uint status;public long timestamp,first,second;public uint multi;}
        [DllImport("pdh",CharSet=CharSet.Unicode)] static extern uint PdhOpenQuery(string? src,nint user,out nint q);
        [DllImport("pdh",CharSet=CharSet.Unicode)] static extern uint PdhAddEnglishCounter(nint q,string path,nint user,out nint c);
        [DllImport("pdh")] static extern uint PdhCollectQueryData(nint q);
        [DllImport("pdh")] static extern uint PdhGetRawCounterValue(nint c,out uint type,out RAW raw);
        [DllImport("pdh")] static extern uint PdhCloseQuery(nint q);
        static double Raw(nint c)=>c!=0&&PdhGetRawCounterValue(c,out _,out var r)==0&&r.status<=1?r.first:double.NaN;
        static double PdhCpu(nint q,nint c)=>q!=0&&PdhCollectQueryData(q)==0?Raw(c)/10000d:double.NaN;
        
        [DllImport("kernel32",SetLastError=true)] static extern nint OpenProcess(uint access,bool inherit,int pid);
        [DllImport("kernel32")] static extern bool CloseHandle(nint h);
        [DllImport("kernel32")] static extern bool GetProcessTimes(nint h,out long create,out long exit,out long kernel,out long user);
        static double Cpu(nint h)=>h!=0&&GetProcessTimes(h,out _,out _,out long k,out long u)?(k+u)/10000d:double.NaN;
        [DllImport("gdi32")] static extern nint CreateRectRgn(int l,int t,int r,int b);
        [DllImport("gdi32")] static extern nint CreateRoundRectRgn(int l,int t,int r,int b,int w,int h);
        [DllImport("gdi32")] static extern int CombineRgn(nint dest,nint a,nint b,int mode);
        [DllImport("user32")] static extern int SetWindowRgn(nint h,nint region,bool redraw);
        [DllImport("user32")] static extern int GetGuiResources(nint proc,uint flags);
        [DllImport("user32")] static extern int SendMessage(nint h,uint m,nuint w,nint l);
        static readonly Proc maskProc=MaskWndProc;
        static nint MaskWndProc(nint h,uint m,nuint w,nint l)
        {
            if(m==0x84)return -1; // HTTRANSPARENT
            if(GpuMask&&m==0xF){BeginPaint(h,out var ps);EndPaint(h,ref ps);return 0;}
            if(GpuMask&&m==0x14)return 1;
            if(m==0x21)return 3; // MA_NOACTIVATE
            return WndProc(h,m,w,l);
        }
        static void MaskApply(nint mask,RECT a,RECT b,int radius)
        {
            nint output=CreateRectRgn(0,0,0,0);
            if(output==0)throw new InvalidOperationException("CreateRectRgn");
            try{
                foreach(var r in new[]{a,b}){
                    nint outer=CreateRectRgn(r.L,r.T,r.R,r.B), inner=CreateRoundRectRgn(r.L,r.T,r.R+1,r.B+1,radius*2,radius*2);
                    try{
                        if(outer==0||inner==0||CombineRgn(outer,outer,inner,4)==0||CombineRgn(output,output,outer,2)==0)
                            throw new InvalidOperationException("Region combination");
                    }finally{if(outer!=0)DeleteObject(outer);if(inner!=0)DeleteObject(inner);}
                }
                if(SetWindowRgn(mask,output,!NoRedraw)==0)throw new InvalidOperationException("SetWindowRgn");
                output=0; // transferred to system
            }finally{if(output!=0)DeleteObject(output);}
        }
        static uint MaskSample(nint target,nint mask,int x,int y)
        {
            var p=new POINT{X=x,Y=y};if(!ClientToScreen(target,ref p))throw new InvalidOperationException("client origin");
            var hit=WindowFromPoint(p);
            if(hit!=target&&hit!=mask&&GetAncestor(hit,2)!=target)throw new InvalidOperationException("fixture occluded");
            var dc=GetDC(0);try{return GetPixel(dc,p.X,p.Y);}finally{ReleaseDC(0,dc);}
        }
        static bool HitPanel(nint target,int x,int y){
            var p=new POINT{X=x,Y=y};ClientToScreen(target,ref p);var hit=WindowFromPoint(p);return hit==target||GetAncestor(hit,2)==target;
        }
        static double P95(List<double> v){v.Sort();return v[(int)Math.Ceiling(v.Count*.95)-1];}
        static (double cpu,long priv,long ws,int handles,int gdi,int user) Stats(Process p){
            p.Refresh();return(p.TotalProcessorTime.TotalMilliseconds,p.PrivateMemorySize64,p.WorkingSet64,p.HandleCount,GetGuiResources(p.Handle,0),GetGuiResources(p.Handle,1));
        }
        public static async Task RunMaskComparison()
        {
            nint a=0,b=0,ta=0,tb=0,mask=0,gpu=0,inst=GetModuleHandle(null);
            string cls="TouchToys.MaskSource."+Environment.ProcessId,mc=cls+".Mask";
            Window? window=null;bool reg=false,regMask=false;
            Windows.System.DispatcherQueueController? vectorQueue=null;
            async Task RetireQueue(){if(vectorQueue==null)return;var q=vectorQueue;var dq=q.DispatcherQueue;await q.ShutdownQueueAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(3));vectorQueue=null;bool admits=dq.TryEnqueue(()=>{});Console.WriteLine($"OS_QUEUE_SHUTDOWN_COMPLETE=True acceptsAfterShutdown={admits} currentStillPresent={Windows.System.DispatcherQueue.GetForCurrentThread()!=null}");if(admits)throw new InvalidOperationException("queue admits after shutdown");}
            var oldForeground=GetForegroundWindow();
            using var self=Process.GetCurrentProcess();
            using var dwm=Process.GetProcessesByName("dwm").First(p=>p.SessionId==self.SessionId);
            nint dwmHandle=OpenProcess(0x1000,false,dwm.Id), query=0, cpuCounter=0, idCounter=0;
            // Raw PerfProc process counter is readable without opening the protected DWM process.
            if(PdhOpenQuery(null,0,out query)==0){
                string name="dwm";
                if(PdhAddEnglishCounter(query,@"\Process("+name+@")\ID Process",0,out idCounter)!=0||
                    PdhAddEnglishCounter(query,@"\Process("+name+@")\% Processor Time",0,out cpuCounter)!=0||
                    PdhCollectQueryData(query)!=0||Raw(idCounter)!=dwm.Id){PdhCloseQuery(query);query=0;cpuCounter=0;}
            }
            double DwmCpu()=>dwmHandle!=0?Cpu(dwmHandle):PdhCpu(query,cpuCounter);
            try{
                Console.WriteLine($"DWM_CPU_QUERY_AVAILABLE={!double.IsNaN(DwmCpu())}");
                var wc=new WC{proc=callback,instance=inst,name=cls};Check(RegisterClass(ref wc)!=0,"source class");reg=true;
                wc=new WC{proc=maskProc,instance=inst,name=mc};Check(RegisterClass(ref wc)!=0,"mask class");regMask=true;
                var root=new Canvas{Background=Brush(Dark)};
                var first=Card(root,24,24,Dark,out var imgA,out _);
                var second=Card(root,264,24,Dark,out var imgB,out _);
                window=new Window{Title="TouchToys isolated shared mask A/B",Content=root,ExtendsContentIntoTitleBar=true};
                var hwnd=WinRT.Interop.WindowNative.GetWindowHandle(window);
                var aw=window.AppWindow;((OverlappedPresenter)aw.Presenter).SetBorderAndTitleBar(false,false);
                var area=DisplayArea.Primary.WorkArea;double dpi=GetDpiForWindow(hwnd)/96d;
                int px(double d)=>(int)Math.Round(d*dpi);
                int w=px(510),h=px(230),x=area.X+Math.Max(0,(area.Width-w)/2),y=area.Y+Math.Max(0,(area.Height-h)/2);
                Check(area.Width>=w&&area.Height>=h,"fixture fits");
                a=CreateWindowEx(0x08000080,cls,"Synthetic A",0x80000000,x,y,px(240),px(160),0,0,inst,0);
                b=CreateWindowEx(0x08000080,cls,"Synthetic B",0x80000000,x,y,px(240),px(160),0,0,inst,0);
                Check(a!=0&&b!=0,"owned sources");
                ShowWindow(a,4);Paint(a,Red);ShowWindow(b,4);Paint(b,Yellow);
                aw.MoveAndResize(new RectInt32(x,y,w,h));window.Activate();
                Check(SetWindowPos(hwnd,-1,x,y,w,h,SWP_NOACTIVATE|SWP_SHOWWINDOW),"panel topmost");await Task.Delay(450);root.UpdateLayout();
                Check(SetWindowPos(hwnd,-1,x,y,w,h,SWP_NOACTIVATE|SWP_SHOWWINDOW),"panel reasserted");await Wait(150);
                dpi=root.XamlRoot.RasterizationScale;int radius=px(14);
                RECT ra=Bounds(imgA,root,dpi),rb=Bounds(imgB,root,dpi);
                int ax=(ra.L+ra.R)/2,ay=(ra.T+ra.B)/2,bx=(rb.L+rb.R)/2,by=(rb.T+rb.B)/2;
                var origin=new POINT();Check(ClientToScreen(hwnd,ref origin),"panel client origin");GetClientRect(hwnd,out var client);
                Console.WriteLine($"ENV gpu={GpuMask} vector={VectorMask} cadenceRender={RenderCadence} noRedraw={NoRedraw} build={Environment.OSVersion.Version} dpi={dpi} client={client.W}x{client.H} logicalCpus={Environment.ProcessorCount}");
                void UpdateMask(RECT r1,RECT r2){if(GpuMask)HR(VectorMask?GpuVectorUpdate(gpu,r1,r2):GpuMaskUpdate(gpu,r1,r2),"GPU update");else MaskApply(mask,r1,r2,radius);}
                void CreateMask(){
                    mask=CreateWindowEx(GpuMask?0x082000A0u:0x080800A0u,mc,"Owned shared corner mask",0x80000000,origin.X,origin.Y,client.W,client.H,hwnd,0,inst,0);
                    if(mask==0)throw new InvalidOperationException("mask creation");
                    if(VectorMask&&Windows.System.DispatcherQueue.GetForCurrentThread()==null){
                        var qBefore=Stats(self);long qStart=Stopwatch.GetTimestamp();HR(CreateDispatcherQueueController(new QueueOptions{Size=12,Thread=2,Apartment=0},out var abi),"create current-thread OS queue");
                        try{vectorQueue=WinRT.MarshalInspectable<Windows.System.DispatcherQueueController>.FromAbi(abi);}finally{Marshal.Release(abi);}
                        var qAfter=Stats(self);Console.WriteLine($"OS_QUEUE_SETUP_MS={Stopwatch.GetElapsedTime(qStart).TotalMilliseconds:F3} privDeltaKB={(qAfter.priv-qBefore.priv)/1024} wsDeltaKB={(qAfter.ws-qBefore.ws)/1024} handleDelta={qAfter.handles-qBefore.handles}");
                    }
                    if(GpuMask)HR(VectorMask?GpuVectorCreate(mask,radius,Dark,out gpu):GpuMaskCreate(mask,radius,Dark,out gpu),"GPU create");
                    else{colors[mask]=Dark;if(!SetLayeredWindowAttributes(mask,0,255,2))throw new InvalidOperationException("layered alpha");}
                    UpdateMask(ra,rb);
                    if(!SetWindowPos(mask,-1,origin.X,origin.Y,client.W,client.H,SWP_NOACTIVATE|SWP_SHOWWINDOW))throw new InvalidOperationException("mask position");
                    if(!GpuMask)Paint(mask,Dark);
                }
                void ReleaseMask(){if(gpu!=0){var state=gpu;gpu=0;HR(VectorMask?GpuVectorDestroy(state):GpuMaskDestroy(state),"GPU retire");}if(mask!=0){if(!DestroyWindow(mask))throw new InvalidOperationException("mask destroy");colors.Remove(mask);mask=0;}}
                void Register(){HR(DwmRegisterThumbnail(hwnd,a,out ta),"A");HR(DwmRegisterThumbnail(hwnd,b,out tb),"B");Apply(ta,Props(ra));Apply(tb,Props(rb));}
                void Release(){HR(DwmUnregisterThumbnail(ta),"release A");ta=0;HR(DwmUnregisterThumbnail(tb),"release B");tb=0;ReleaseMask();}
                bool Corners(RECT r,uint expected)=>new[]{(r.L+2,r.T+2),(r.R-3,r.T+2),(r.L+2,r.B-3),(r.R-3,r.B-3)}.All(p=>Near(MaskSample(hwnd,mask,p.Item1,p.Item2),expected));
                // Functional proof before paired benchmark.
                Register();await Wait();Check(Corners(ra,Red)&&Corners(rb,Yellow),"single HWND exposes all eight square corners");
                var foregroundBeforeMask=GetForegroundWindow();var coldStart=Stopwatch.GetTimestamp();CreateMask();Console.WriteLine($"COLD_MASK_SETUP_MS={Stopwatch.GetElapsedTime(coldStart).TotalMilliseconds:F3}");await Wait();Check(GetForegroundWindow()==foregroundBeforeMask,"mask does not activate");
                Check(Corners(ra,Dark)&&Corners(rb,Dark),"shared mask covers all eight corners");
                if(GpuMask){
                    int blend=0;for(int yy=0;yy<radius;yy++)for(int xx=0;xx<radius;xx++){var p=MaskSample(hwnd,mask,ra.L+xx,ra.T+yy);if(!Near(p,Dark)&&!Near(p,Red))blend++;}
                    Console.WriteLine($"AA_BLEND_PIXELS={blend}");Check(blend>0,"antialiased transition pixels");
                }
                Check(Near(MaskSample(hwnd,mask,ax,ay),Red)&&Near(MaskSample(hwnd,mask,bx,by),Yellow),"both centers remain live");
                Console.WriteLine($"HIT corner={HitPanel(hwnd,ra.L+2,ra.T+2)} center={HitPanel(hwnd,ax,ay)} maskHitTest={SendMessage(mask,0x84,0,0)} foregroundPanel={GetForegroundWindow()==hwnd}");
                Check(HitPanel(hwnd,ra.L+2,ra.T+2)&&HitPanel(hwnd,ax,ay)&&SendMessage(mask,0x84,0,0)==-1,"window hit-test pass-through at corner and center");
                Paint(a,Blue);Paint(b,Cyan);await Wait();Check(Near(MaskSample(hwnd,mask,ax,ay),Blue)&&Near(MaskSample(hwnd,mask,bx,by),Cyan)&&Corners(ra,Dark),"source updates without mask update");
                for(int i=0;i<8;i++){
                    ((TranslateTransform)first.RenderTransform).Y=i%2==0?16:0;((TranslateTransform)second.RenderTransform).Y=i%2==0?0:16;
                    var na=Bounds(imgA,root,dpi);var nb=Bounds(imgB,root,dpi);
                    Apply(ta,Props(na));Apply(tb,Props(nb));UpdateMask(na,nb);await Wait(40);
                    Check(Corners(na,Dark)&&Corners(nb,Dark)&&Near(MaskSample(hwnd,mask,(na.L+na.R)/2,(na.T+na.B)/2),Blue)&&Near(MaskSample(hwnd,mask,(nb.L+nb.R)/2,(nb.T+nb.B)/2),Cyan),"moving corners "+i);
                }
                ((TranslateTransform)first.RenderTransform).Y=0;((TranslateTransform)second.RenderTransform).Y=0;Release();await Wait();
                Paint(a,Red);Paint(b,Yellow);
                // ABBA BAAB repeated in same process, identical two-thumb motion workload, no WGC or PNG.
                foreach(var dual in new[]{false,true,true,false,true,false,false,true}){
                    string mode=dual?(GpuMask?(VectorMask?"VECTOR":"GPU"):"DUAL"):"SINGLE";
                    await Wait(100);var pre=Stats(self);var start=Stopwatch.GetTimestamp();
                    Register();if(dual)CreateMask();
                    double setup=Stopwatch.GetElapsedTime(start).TotalMilliseconds;
                    await Wait(20);
                    var firstMs=Stopwatch.GetElapsedTime(start).TotalMilliseconds;
                    Check(Near(MaskSample(hwnd,mask,ax,ay),Red)&&(!dual||Corners(ra,Dark)),mode+" first sample");
                    await Wait(100);
                    var ready=Stats(self);var cpu0=ready.cpu;double dwm0=DwmCpu();
                    var api=new List<double>();var frame=new List<double>();long begin=Stopwatch.GetTimestamp(),last=begin;
                    void Tick(int i){
                        ((TranslateTransform)first.RenderTransform).Y=Math.Sin(i*Math.PI/30)*12;
                        ((TranslateTransform)second.RenderTransform).Y=Math.Cos(i*Math.PI/30)*12;
                        var na=Bounds(imgA,root,dpi);var nb=Bounds(imgB,root,dpi);
                        long tick=Stopwatch.GetTimestamp();Apply(ta,Props(na));Apply(tb,Props(nb));if(dual)UpdateMask(na,nb);
                        api.Add(Stopwatch.GetElapsedTime(tick).TotalMilliseconds);
                        if(RenderCadence&&i%4==0){Paint(a,i%8==0?Blue:Red);Paint(b,i%8==0?Cyan:Yellow);}
                    }
                    if(RenderCadence){
                        var done=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
                        int i=0;
                        EventHandler<object>? render=null;
                        render=(_,_)=>{
                            try{
                                long now=Stopwatch.GetTimestamp();if(i>0)frame.Add(Stopwatch.GetElapsedTime(last,now).TotalMilliseconds);last=now;
                                Tick(i++);
                                if(i==120){CompositionTarget.Rendering-=render;done.TrySetResult();}
                            }catch(Exception ex){CompositionTarget.Rendering-=render;done.TrySetException(ex);}
                        };
                        CompositionTarget.Rendering+=render;
                        try{await done.Task.WaitAsync(TimeSpan.FromSeconds(12));}finally{CompositionTarget.Rendering-=render;}
                        Paint(a,Red);Paint(b,Yellow);
                    }else for(int i=0;i<120;i++){
                        Tick(i);
                        await Task.Delay(16);long now=Stopwatch.GetTimestamp();frame.Add(Stopwatch.GetElapsedTime(last,now).TotalMilliseconds);last=now;
                    }
                    double elapsed=Stopwatch.GetElapsedTime(begin).TotalMilliseconds;
                    var end=Stats(self);double dwmCpu=DwmCpu()-dwm0;
                    ((TranslateTransform)first.RenderTransform).Y=0;((TranslateTransform)second.RenderTransform).Y=0;
                    Apply(ta,Props(ra));Apply(tb,Props(rb));if(dual)UpdateMask(ra,rb);await Wait(50);
                    Check(Near(MaskSample(hwnd,mask,ax,ay),Red)&&Near(MaskSample(hwnd,mask,bx,by),Yellow)&&(!dual||Corners(ra,Dark)),mode+" 120 requests settled");
                    var ownedMask=mask;Release();await Wait(50);var post=Stats(self);
                    Check(!IsWindow(ownedMask)&&Near(MaskSample(hwnd,0,ax,ay),Dark),"released no stale preview/mask");
                    Console.WriteLine($"AB mode={mode} setup={setup:F3} firstSample={firstMs:F3} apiP95={P95(api):F3} apiMax={api.Max():F3} intervalP95={P95(frame):F3} elapsed={elapsed:F3} appCpuMs={end.cpu-cpu0:F3} dwmCpuMs={dwmCpu:F3} privReadyKB={(ready.priv-pre.priv)/1024} wsReadyKB={(ready.ws-pre.ws)/1024} privEndKB={(end.priv-pre.priv)/1024} wsEndKB={(end.ws-pre.ws)/1024} handlesDelta={ready.handles-pre.handles} gdiDelta={ready.gdi-pre.gdi} userDelta={ready.user-pre.user} postHandlesDelta={post.handles-pre.handles} postGdiDelta={post.gdi-pre.gdi} postUserDelta={post.user-pre.user}");
                }
                Console.WriteLine($"MASK_FIXTURE_DONE checks={checks}");
            }finally{
                if(query!=0)PdhCloseQuery(query);
                if(dwmHandle!=0)CloseHandle(dwmHandle);
                if(ta!=0)Console.WriteLine("cleanup A "+DwmUnregisterThumbnail(ta));if(tb!=0)Console.WriteLine("cleanup B "+DwmUnregisterThumbnail(tb));
                if(gpu!=0){Console.WriteLine("cleanup GPU="+(VectorMask?GpuVectorDestroy(gpu):GpuMaskDestroy(gpu)));gpu=0;}
                if(mask!=0){DestroyWindow(mask);colors.Remove(mask);}await RetireQueue();
                nint target=window==null?0:WinRT.Interop.WindowNative.GetWindowHandle(window);bool restore=target!=0&&GetForegroundWindow()==target;window?.Close();if(restore&&IsWindow(oldForeground))SetForegroundWindow(oldForeground);
                if(a!=0){DestroyWindow(a);colors.Remove(a);}if(b!=0){DestroyWindow(b);colors.Remove(b);}if(regMask)UnregisterClass(mc,inst);if(reg)UnregisterClass(cls,inst);
                Console.WriteLine($"CLEANUP target={IsWindow(target)} mask={IsWindow(mask)} a={IsWindow(a)} b={IsWindow(b)}");GC.KeepAlive(maskProc);GC.KeepAlive(callback);
            }
        }
    }
}
