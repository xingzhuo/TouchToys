using System.Diagnostics;
using System.Runtime.InteropServices;
using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Hosting;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Windowing;
using Windows.Graphics;
using Windows.Foundation;
using Color=Windows.UI.Color;

namespace TouchToys.DwmSingleHwndFixture;

internal static partial class Program
{
    private static int result=1;
    private static TestApp? app;
    [STAThread] static int Main(string[] args)
    {
        if(args.Length==1&&args[0]=="--check-panel-dwm-crop")return Probe.CheckCrop();
        if(args.Length==5&&args[0]=="--panel-dwm-source")return Probe.RunSource(args);
        if(args.Length<1||args.Length>2||args[0]!="--isolated-visible-fixture"||(args.Length==2&&args[1]!="--screen-pixels"&&args[1]!="--compare-mask"&&args[1]!="--compare-mask-rendering"&&args[1]!="--compare-mask-noredraw"&&args[1]!="--compare-mask-gpu"&&args[1]!="--compare-mask-gpu-vector"&&args[1]!="--production-panel-dwm"))return 2;
        Probe.ScreenPixels=args.Length==2; Probe.Production=args.Length==2&&args[1]=="--production-panel-dwm"; Probe.CompareMask=args.Length==2&&args[1].StartsWith("--compare-mask"); Probe.NoRedraw=Probe.CompareMask&&args[1].EndsWith("noredraw"); Probe.VectorMask=Probe.CompareMask&&args[1].EndsWith("vector"); Probe.GpuMask=Probe.VectorMask||(Probe.CompareMask&&args[1].EndsWith("gpu")); Probe.RenderCadence=Probe.GpuMask||(Probe.CompareMask&&args[1].EndsWith("rendering"));
        WinRT.ComWrappersSupport.InitializeComWrappers();
        Application.Start(_=>{
            var queue=Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread();
            SynchronizationContext.SetSynchronizationContext(new Microsoft.UI.Dispatching.DispatcherQueueSynchronizationContext(queue));
            app=new TestApp();
        });
        GC.KeepAlive(app);return result;
    }
    private sealed class TestApp:Application
    {
        protected override async void OnLaunched(LaunchActivatedEventArgs args)
        {
            try{if(Probe.Production)await Probe.RunProduction();else if(Probe.CompareMask)await Probe.RunMaskComparison();else await Probe.Run();result=0;}
            catch(Exception e){Console.Error.WriteLine("FIXTURE_ERROR "+e);}
            finally{Exit();}
        }
    }

    private static partial class Probe
    {
        const uint SWP_NOACTIVATE=0x10,SWP_SHOWWINDOW=0x40;
        const uint Red=0x000000E0, Blue=0x00E00000, Yellow=0x0000DCDC, Cyan=0x00DCDC00, Green=0x0000D000, Dark=0x00302018;
        static Color From(uint bgr)=>Color.FromArgb(255,(byte)bgr,(byte)(bgr>>8),(byte)(bgr>>16));
        static SolidColorBrush Brush(uint bgr)=>new(From(bgr));
        [StructLayout(LayoutKind.Sequential)] struct RECT { public int L,T,R,B; public int W=>R-L; public int H=>B-T; }
        [StructLayout(LayoutKind.Sequential)] struct POINT {public int X,Y;}
        [StructLayout(LayoutKind.Sequential)] struct PROPS {public uint Flags;public RECT Destination,Source;public byte Opacity;[MarshalAs(UnmanagedType.Bool)]public bool Visible;[MarshalAs(UnmanagedType.Bool)]public bool ClientOnly;}
        [StructLayout(LayoutKind.Sequential)] struct PAINT {public nint Dc;[MarshalAs(UnmanagedType.Bool)] public bool Erase;public RECT Rect;[MarshalAs(UnmanagedType.Bool)]public bool Restore,Update;[MarshalAs(UnmanagedType.ByValArray,SizeConst=32)]public byte[] Reserved;}
        delegate nint Proc(nint h,uint m,nuint w,nint l);
        [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)] struct WC {public uint style;public Proc proc;public int clsExtra,wndExtra;public nint instance,icon,cursor,background;public string? menu,name;}
        [DllImport("user32",CharSet=CharSet.Unicode)] static extern ushort RegisterClass(ref WC c);
        [DllImport("user32",CharSet=CharSet.Unicode)] static extern bool UnregisterClass(string name,nint instance);
        [DllImport("kernel32",CharSet=CharSet.Unicode)] static extern nint GetModuleHandle(string? name);
        [DllImport("user32",CharSet=CharSet.Unicode)] static extern nint CreateWindowEx(uint ex,string cls,string title,uint style,int x,int y,int w,int height,nint parent,nint menu,nint instance,nint param);
        [DllImport("user32")] static extern nint DefWindowProc(nint h,uint m,nuint w,nint l);
        [DllImport("user32")] static extern bool DestroyWindow(nint h);
        [DllImport("user32")] static extern bool IsWindow(nint h);
        [DllImport("user32")] static extern bool IsWindowVisible(nint h);
        [DllImport("user32")] static extern bool GetWindowRect(nint h,out RECT r);
        [DllImport("dwmapi")] static extern int DwmGetWindowAttribute(nint h,uint attr,out int value,int bytes);
        [DllImport("dwmapi",EntryPoint="DwmGetWindowAttribute")] static extern int DwmGetFrameBounds(nint h,uint attr,out RECT rect,int bytes);
        [DllImport("user32")] static extern bool ShowWindow(nint h,int command);
        [DllImport("user32")] static extern bool SetWindowPos(nint h,nint after,int x,int y,int w,int height,uint flags);
        [DllImport("user32")] static extern bool GetClientRect(nint h,out RECT r);
        [DllImport("user32")] static extern bool ClientToScreen(nint h,ref POINT p);
        [DllImport("user32")] static extern uint GetDpiForWindow(nint h);
        [DllImport("user32")] static extern nint GetForegroundWindow();
        [DllImport("user32")] static extern bool SetForegroundWindow(nint h);
        [DllImport("user32")] static extern nint WindowFromPoint(POINT p);
        [DllImport("user32")] static extern nint GetAncestor(nint h,uint flags);
        [DllImport("user32")] static extern nint GetDC(nint h);
        [DllImport("user32")] static extern int ReleaseDC(nint h,nint dc);
        [DllImport("gdi32")] static extern uint GetPixel(nint dc,int x,int y);
        [DllImport("user32")] static extern nint BeginPaint(nint h,out PAINT ps);
        [DllImport("user32")] static extern bool EndPaint(nint h,ref PAINT ps);
        [DllImport("user32")] static extern int FillRect(nint dc,ref RECT r,nint brush);
        [DllImport("gdi32")] static extern nint CreateSolidBrush(uint color);
        [DllImport("gdi32")] static extern bool DeleteObject(nint obj);
        [DllImport("user32")] static extern bool InvalidateRect(nint h,nint rect,bool erase);
        [DllImport("user32")] static extern bool UpdateWindow(nint h);
        [DllImport("user32")] static extern bool IsIconic(nint h);
        [DllImport("user32",EntryPoint="GetWindowLongPtrW")] static extern nint GetWindowLongPtr(nint h,int i);
        [DllImport("user32",EntryPoint="SetWindowLongPtrW")] static extern nint SetWindowLongPtr(nint h,int i,nint val);
        [DllImport("user32")] static extern bool SetLayeredWindowAttributes(nint h,uint key,byte alpha,uint flags);
        [DllImport("dwmapi")] static extern int DwmRegisterThumbnail(nint dest,nint src,out nint thumb);
        [DllImport("dwmapi")] static extern int DwmUpdateThumbnailProperties(nint thumb,ref PROPS props);
        [DllImport("dwmapi")] static extern int DwmUnregisterThumbnail(nint thumb);
        [DllImport("dwmapi")] static extern int DwmQueryThumbnailSourceSize(nint thumb,out POINT size);
        [DllImport("dwmapi")] static extern int DwmFlush();
        static readonly Dictionary<nint,uint> colors=new();
        static readonly Proc callback=WndProc;
        static int checks;
        static nint WndProc(nint h,uint m,nuint w,nint l)
        {
            if(m==0xF){var dc=BeginPaint(h,out var ps);if(dc!=0){GetClientRect(h,out var r);var br=CreateSolidBrush(colors.GetValueOrDefault(h,Dark));FillRect(dc,ref r,br);DeleteObject(br);EndPaint(h,ref ps);}return 0;}
            if(m==0x14)return 1;
            return DefWindowProc(h,m,w,l);
        }
        static void Check(bool ok,string name){Console.WriteLine((ok?"PASS ":"FAIL ")+name);checks++;if(!ok)throw new InvalidOperationException(name);}
        static void HR(int hr,string name){if(hr<0)throw new InvalidOperationException(name+" HRESULT=0x"+hr.ToString("X8"));}
        static void Paint(nint h,uint color){colors[h]=color;InvalidateRect(h,0,false);UpdateWindow(h);}
        internal static bool ScreenPixels;
        static nint sampleTarget;
        static System.Drawing.Bitmap? captured;
        static int captureX,captureY;
        static async Task Wait(int ms=120){
            HR(DwmFlush(),"DwmFlush");await Task.Delay(ms);
            if(sampleTarget==0)return;
            // WGC is used ONLY as a measurement instrument for the owned fixture, never to render the DWM preview.
            using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(2));
            var png=await TouchAssistant.Native.WindowSnapshot.Capture(sampleTarget,timeout.Token);
            if(png==null)throw new InvalidOperationException("No measurement frame from owned target");
            using var memory=new MemoryStream(png);using var frame=new System.Drawing.Bitmap(memory);
            captured?.Dispose();captured=new System.Drawing.Bitmap(frame);
            GetClientRect(sampleTarget,out var client);GetWindowRect(sampleTarget,out var outer);var origin=new POINT();ClientToScreen(sampleTarget,ref origin);
            if(captured.Width==client.W&&captured.Height==client.H){captureX=captureY=0;}
            else if(captured.Width==outer.W&&captured.Height==outer.H){captureX=origin.X-outer.L;captureY=origin.Y-outer.T;}
            else if(DwmGetFrameBounds(sampleTarget,9,out var frameBounds,16)==0&&captured.Width==frameBounds.W&&captured.Height==frameBounds.H){captureX=origin.X-frameBounds.L;captureY=origin.Y-frameBounds.T;}
            else if(Math.Abs(captured.Width-client.W)<=2&&Math.Abs(captured.Height-client.H)<=2){captureX=captureY=0;}
            else throw new InvalidOperationException($"Unrecognized capture geometry {captured.Width}x{captured.Height} client={client.W}x{client.H} outer={outer.W}x{outer.H}");
        }
        static bool Near(uint a,uint b,int tol=18)=>a!=0xffffffff&&Math.Abs((int)(a&255)-(int)(b&255))<=tol&&Math.Abs((int)((a>>8)&255)-(int)((b>>8)&255))<=tol&&Math.Abs((int)((a>>16)&255)-(int)((b>>16)&255))<=tol;
        static uint Sample(nint h,int x,int y)
        {
            if(h==sampleTarget&&captured!=null){var c=captured.GetPixel(x+captureX,y+captureY);return (uint)(c.R|(c.G<<8)|(c.B<<16));}
            var p=new POINT{X=x,Y=y};if(!ClientToScreen(h,ref p))throw new InvalidOperationException("ClientToScreen");
            var hit=WindowFromPoint(p);if(hit!=h&&GetAncestor(hit,2)!=h){GetWindowRect(h,out var r);GetClientRect(h,out var c);DwmGetWindowAttribute(h,14,out int cloaked,4);throw new InvalidOperationException($"Fixture occluded or sample outside target (refusing unrelated screen sample): target={h:X} hit={hit:X} root={GetAncestor(hit,2):X} coords={p.X},{p.Y} rect={r.L},{r.T},{r.R},{r.B} client={c.W},{c.H} visible={IsWindowVisible(h)} cloaked={cloaked} foreground={GetForegroundWindow():X}");}
            var dc=GetDC(0);try{return GetPixel(dc,p.X,p.Y);}finally{ReleaseDC(0,dc);}
        }
        static string Hex(uint c)=>c.ToString("X6");
        static async Task<(uint Pixel,double Ms)> Observe(nint h,int x,int y,uint expected)
        {
            long t=Stopwatch.GetTimestamp();uint pixel=0xffffffff;
            for(int i=0;i<12;i++){await Wait(20);pixel=Sample(h,x,y);if(Near(pixel,expected))break;}
            return (pixel,Stopwatch.GetElapsedTime(t).TotalMilliseconds);
        }
        static PROPS Props(RECT dest,byte alpha=255,bool visible=true,RECT? source=null)=>new(){Flags=1|4|8|16|(source.HasValue?2u:0),Destination=dest,Source=source??default,Opacity=alpha,Visible=visible,ClientOnly=false};
        static void Apply(nint thumbnail,PROPS p)=>HR(DwmUpdateThumbnailProperties(thumbnail,ref p),"Update");
        static Border Card(Canvas root,double x,double y,uint color,out Border image,out Border overlay)
        {
            var grid=new Grid();
            image=new Border{Background=Brush(color),Margin=new Thickness(0,0,0,30)};
            grid.Children.Add(image);
            var caption=new Border{Background=Brush(Dark),Height=30,VerticalAlignment=VerticalAlignment.Bottom,Child=new TextBlock{Text="FIXTURE CAPTION",Foreground=Brush(Green),FontSize=12}};
            grid.Children.Add(caption);
            overlay=new Border{Background=Brush(Green),HorizontalAlignment=HorizontalAlignment.Left,VerticalAlignment=VerticalAlignment.Top,Width=36,Height=36,Margin=new Thickness(32,30,0,0)};
            grid.Children.Add(overlay);
            var card=new Border{Width=200,Height=150,Background=Brush(Dark),CornerRadius=new CornerRadius(14),Child=grid,RenderTransform=new TranslateTransform()};
            Canvas.SetLeft(card,x);Canvas.SetTop(card,y);root.Children.Add(card);
            card.SizeChanged+=(_,_)=>{var visual=ElementCompositionPreview.GetElementVisual(card);var g=visual.Compositor.CreateRoundedRectangleGeometry();g.Size=new((float)card.ActualWidth,(float)card.ActualHeight);g.CornerRadius=new(14);visual.Clip=visual.Compositor.CreateGeometricClip(g);};
            return card;
        }
        static RECT Bounds(FrameworkElement el,UIElement root,double dpi,double inset=0)
        {
            var p=el.TransformToVisual(root).TransformPoint(new Point(0,0));
            int Px(double d)=>(int)Math.Round(d*dpi);
            return new(){L=Px(p.X+inset),T=Px(p.Y+inset),R=Px(p.X+el.ActualWidth-inset),B=Px(p.Y+el.ActualHeight-inset)};
        }
        public static async Task Run()
        {
            nint a=0,b=0,ta=0,tb=0,inst=GetModuleHandle(null);bool registered=false;
            Window? window=null;
            string cls="TouchToys.Isolated.DwmSource."+Environment.ProcessId;
            var oldForeground=GetForegroundWindow();
            try{
                var wc=new WC{proc=callback,instance=inst,name=cls};Check(RegisterClass(ref wc)!=0,"synthetic source class");registered=true;
                var root=new Canvas{Background=Brush(Dark)};
                var first=Card(root,24,24,Red,out var imgA,out var markA);
                var second=Card(root,264,24,Yellow,out var imgB,out _);
                window=new Window{Title="TouchToys isolated DWM thumbnail test",Content=root,ExtendsContentIntoTitleBar=true};
                var hwnd=WinRT.Interop.WindowNative.GetWindowHandle(window);
                var aw=window.AppWindow;((OverlappedPresenter)aw.Presenter).SetBorderAndTitleBar(false,false);
                var area=DisplayArea.Primary.WorkArea;double dpi=GetDpiForWindow(hwnd)/96d;
                int px(double d)=>(int)Math.Round(d*dpi);
                int w=px(510),h=px(230),x=area.X+Math.Max(0,(area.Width-w)/2),y=area.Y+Math.Max(0,(area.Height-h)/2);
                Check(area.Width>=w&&area.Height>=h,"fixture fits monitor");
                a=CreateWindowEx(0x08000080,cls,"Synthetic source A",0x80000000,x+px(30),y+px(25),px(240),px(160),0,0,inst,0);
                b=CreateWindowEx(0x08000080,cls,"Synthetic source B",0x80000000,x+px(100),y+px(35),px(240),px(160),0,0,inst,0);
                Check(a!=0&&b!=0,"two owned source windows");
                ShowWindow(a,4);Paint(a,Red);ShowWindow(b,4);Paint(b,Yellow);
                aw.MoveAndResize(new RectInt32(x,y,w,h));window.Activate();
                Check(SetWindowPos(hwnd,-1,x,y,w,h,SWP_NOACTIVATE|SWP_SHOWWINDOW),"single no-activate destination");
                await Task.Delay(450);root.UpdateLayout();
                Check(SetWindowPos(hwnd,-1,x,y,w,h,SWP_NOACTIVATE|SWP_SHOWWINDOW),"destination reasserted after WinUI layout");
                sampleTarget=ScreenPixels?0:hwnd;await Wait(150);
                Console.WriteLine($"MEASUREMENT_MODE={(ScreenPixels?"SCREEN_PIXELS":"WGC_OWNED_TARGET")}  {captured?.Width}x{captured?.Height} offset={captureX},{captureY} TARGET={hwnd:X} SOURCE_A={a:X} SOURCE_B={b:X} exstyle={GetWindowLongPtr(hwnd,-20):X} oldForeground={oldForeground:X}");
                dpi=root.XamlRoot.RasterizationScale;
                Check(imgA.ActualWidth>0&&imgB.ActualWidth>0,"WinUI cards realized");
                RECT ra=Bounds(imgA,root,dpi),rb=Bounds(imgB,root,dpi),mark=Bounds(markA,root,dpi);
                int ax=(ra.L+ra.R)/2,ay=(ra.T+ra.B)/2,bx=(rb.L+rb.R)/2,by=(rb.T+rb.B)/2,mx=(mark.L+mark.R)/2,my=(mark.T+mark.B)/2;
                uint baseA=Sample(hwnd,ax,ay),baseB=Sample(hwnd,bx,by),baseCorner=Sample(hwnd,ra.L+2,ra.T+2),baseMark=Sample(hwnd,mx,my);
                Console.WriteLine($"BASELINE A={Hex(baseA)} B={Hex(baseB)} corner={Hex(baseCorner)} marker={Hex(baseMark)} root={root.ActualWidth},{root.ActualHeight} dpi={dpi} ra={ra.L},{ra.T},{ra.R},{ra.B} rb={rb.L},{rb.T},{rb.R},{rb.B} markerPos={mx},{my}");Check(Near(baseA,Red)&&Near(baseB,Yellow)&&Near(baseCorner,Dark)&&Near(baseMark,Green),"baseline XAML clip and foreground marker colors");
                imgA.Background=Brush(Dark);imgB.Background=Brush(Dark);await Wait();
                long start=Stopwatch.GetTimestamp();
                HR(DwmRegisterThumbnail(hwnd,a,out ta),"register A");HR(DwmRegisterThumbnail(hwnd,b,out tb),"register B");
                Check(ta!=0&&tb!=0&&ta!=tb,"two thumbnails on ONE existing WinUI HWND");
                Apply(ta,Props(ra));Apply(tb,Props(rb));
                Console.WriteLine("REGISTER_AND_UPDATE_MS="+Stopwatch.GetElapsedTime(start).TotalMilliseconds.ToString("F3"));
                var firstFrame=await Observe(hwnd,ax,ay,Red);
                Check(Near(firstFrame.Pixel,Red)&&Near(Sample(hwnd,bx,by),Yellow),"two simultaneous live previews");
                Console.WriteLine("FIRST_VISIBLE_SAMPLE_MS="+firstFrame.Ms.ToString("F3"));
                uint corner=Sample(hwnd,ra.L+2,ra.T+2),marker=Sample(hwnd,mx,my),caption=Sample(hwnd,ax,ra.B+px(12));
                Console.WriteLine($"FULL_RECT corner={Hex(corner)} baseline={Hex(baseCorner)} cornerParity={Near(corner,baseCorner)} marker={Hex(marker)} baseline={Hex(baseMark)} foregroundParity={Near(marker,baseMark)} caption={Hex(caption)}");
                Paint(a,Blue);Paint(b,Cyan);
                var changed=await Observe(hwnd,ax,ay,Blue);
                Check(Near(changed.Pixel,Blue)&&Near(Sample(hwnd,bx,by),Cyan),"both occluded sources update without thumbnail re-register or recapture");
                Console.WriteLine("CHANGE_VISIBLE_SAMPLE_MS="+changed.Ms.ToString("F3"));
                // Test a continuous set of moving geometry/content changes with actual pixel observations.
                int moves=0;long started=Stopwatch.GetTimestamp();var moveTimes=new List<double>();
                for(int i=0;i<12;i++){
                    ((TranslateTransform)first.RenderTransform).Y=i%2==0?16:0;
                    var nr=Bounds(imgA,root,dpi);long t=Stopwatch.GetTimestamp();Apply(ta,Props(nr));
                    Paint(a,i%2==0?Red:Blue);
                    var obs=await Observe(hwnd,(nr.L+nr.R)/2,(nr.T+nr.B)/2,i%2==0?Red:Blue);
                    if(Near(obs.Pixel,i%2==0?Red:Blue))moves++;moveTimes.Add(Stopwatch.GetElapsedTime(t).TotalMilliseconds);
                }
                moveTimes.Sort();Check(moves==12,"independent card geometry and live source update 12/12");
                Console.WriteLine($"MOVE_TOTAL_MS={Stopwatch.GetElapsedTime(started).TotalMilliseconds:F3} MOVE_SAMPLE_P95_MS={moveTimes[(int)Math.Ceiling(moveTimes.Count*.95)-1]:F3}");
                var inset=Bounds(imgA,root,dpi,8);Apply(ta,Props(inset));await Wait();
                Console.WriteLine($"INSET_8DIP cornerParity={Near(Sample(hwnd,ra.L+2,ra.T+2),baseCorner)} markerParity={Near(Sample(hwnd,mx,my),baseMark)} live={Near(Sample(hwnd,ax,ay),Blue)}");
                Check(Near(Sample(hwnd,ra.L+2,ra.T+2),baseCorner)&&Near(Sample(hwnd,ax,ay),Blue),"8 DIP inset preserves corner and live center");
                // Existing gamepad selection ring can be outside the inset preview.
                first.BorderBrush=Brush(Green);first.BorderThickness=new Thickness(2);root.UpdateLayout();
                var ring=Bounds(first,root,dpi);var insetRing=Bounds(imgA,root,dpi,8);Apply(ta,Props(insetRing));await Wait();
                var ringPixel=Sample(hwnd,ring.L+1,(ring.T+ring.B)/2);
                Check(Near(ringPixel,Green),"selection border outside thumbnail remains visible");
                first.BorderThickness=new Thickness(0);first.BorderBrush=null;root.UpdateLayout();Apply(ta,Props(ra));await Wait();
                // Group overlap: measure ordering, but it is not a documented z-order contract.
                var overlap=new RECT{L=ra.R-px(50),T=ra.T+px(20),R=ra.R+px(80),B=ra.B-px(10)};
                int ox=ra.R-px(20),oy=ay;
                Apply(tb,Props(overlap));await Wait();
                var overlapBefore=Sample(hwnd,ox,oy);Apply(ta,Props(ra));await Wait();
                var overlapAfter=Sample(hwnd,ox,oy);
                Console.WriteLine($"GROUP_OVERLAP before={Hex(overlapBefore)} afterAUpdate={Hex(overlapAfter)} expectedA={Hex(Blue)} expectedB={Hex(Cyan)}");
                Apply(tb,Props(rb));await Wait();
                if(ScreenPixels){
                    // Drive the existing visual transform and direct DWM rectangle at animation cadence.
                    // No frame capture, PNG, worker, or per-card HWND participates.
                    var timings=new List<double>();long animStart=Stopwatch.GetTimestamp();
                    for(int i=0;i<60;i++){
                        ((TranslateTransform)first.RenderTransform).Y=Math.Sin(i*Math.PI/30)*12;
                        var nr=Bounds(imgA,root,dpi);long t=Stopwatch.GetTimestamp();
                        Apply(ta,Props(nr));timings.Add(Stopwatch.GetElapsedTime(t).TotalMilliseconds);
                        await Task.Delay(16);
                    }
                    ((TranslateTransform)first.RenderTransform).Y=0;Apply(ta,Props(ra));await Wait();
                    timings.Sort();Check(Near(Sample(hwnd,ax,ay),Blue)&&Near(Sample(hwnd,bx,by),Cyan),"60 animation updates settle on correct two previews");
                    Console.WriteLine($"ANIMATION_60 elapsedMs={Stopwatch.GetElapsedTime(animStart).TotalMilliseconds:F3} apiP95Ms={timings[56]:F3} apiMaxMs={timings[^1]:F3}");
                }
                // Source crop using the documented rectangular source/destination fields.
                HR(DwmQueryThumbnailSourceSize(ta,out var ss),"query source");
                RECT rightHalf=new(){L=ra.L+ra.W/2,T=ra.T,R=ra.R,B=ra.B};
                Apply(ta,Props(rightHalf,255,true,new RECT{L=ss.X/2,T=0,R=ss.X,B=ss.Y}));await Wait();
                Check(Near(Sample(hwnd,ra.L+px(12),ay),Dark)&&Near(Sample(hwnd,ra.R-px(16),ay),Blue),"rectangular viewport crop keeps outside clear");
                Apply(ta,Props(ra,128,true,new RECT{L=0,T=0,R=ss.X,B=ss.Y}));await Wait();
                uint alpha=Sample(hwnd,ax,ay);Console.WriteLine("THUMBNAIL_ALPHA_128="+Hex(alpha));
                Check(!Near(alpha,Blue)&&!Near(alpha,Dark),"thumbnail opacity blends");
                Apply(ta,Props(ra));await Wait();
                // Stage applies WS_EX_LAYERED and SetLayeredWindowAttributes during reveal.
                var style=GetWindowLongPtr(hwnd,-20);SetWindowLongPtr(hwnd,-20,style|(nint)0x80000);
                bool layered=SetLayeredWindowAttributes(hwnd,0,255,2);await Wait();
                uint layeredPixel=Sample(hwnd,ax,ay);Console.WriteLine($"LAYERED_ALPHA255 success={layered} pixel={Hex(layeredPixel)} parity={Near(layeredPixel,Blue)}");
                SetWindowLongPtr(hwnd,-20,style);await Wait();
                ShowWindow(a,6);await Wait(300);
                Console.WriteLine($"MINIMIZED iconic={IsIconic(a)} frame={Hex(Sample(hwnd,ax,ay))} retained={Near(Sample(hwnd,ax,ay),Blue)}");
                Apply(ta,Props(ra,0,false));Apply(tb,Props(rb,0,false));await Wait();
                Check(Near(Sample(hwnd,ax,ay),Dark)&&Near(Sample(hwnd,bx,by),Dark),"hide relationships clear both previews");
                HR(DwmUnregisterThumbnail(ta),"unregister A");ta=0;
                HR(DwmUnregisterThumbnail(tb),"unregister B");tb=0;await Wait();
                Check(Near(Sample(hwnd,ax,ay),Dark)&&Near(Sample(hwnd,bx,by),Dark),"unregistered previews stay cleared");
                if(ScreenPixels){
                    // Repeated admission/close uses the SAME destination, with checked HRESULTs.
                    long churn=Stopwatch.GetTimestamp();
                    for(int i=0;i<100;i++){
                        HR(DwmRegisterThumbnail(hwnd,b,out tb),"churn register");Apply(tb,Props(rb));HR(DwmUnregisterThumbnail(tb),"churn unregister");tb=0;
                    }
                    await Wait();Check(Near(Sample(hwnd,bx,by),Dark),"100 checked registration/release cycles leave no visible stale preview");
                    Console.WriteLine($"CHURN_100_MS={Stopwatch.GetElapsedTime(churn).TotalMilliseconds:F3}");
                }
                Console.WriteLine($"TARGET_FOREGROUND={GetForegroundWindow()==hwnd}");
                Console.WriteLine($"DWM_FIXTURE_DONE checks={checks} dpi={dpi:F2} fullCornerParity={Near(corner,baseCorner)} foregroundParity={Near(marker,baseMark)} layerParity={Near(layeredPixel,Blue)}");
            }finally{
                if(ta!=0)Console.WriteLine("CLEANUP_UNREGISTER_A="+DwmUnregisterThumbnail(ta));
                if(tb!=0)Console.WriteLine("CLEANUP_UNREGISTER_B="+DwmUnregisterThumbnail(tb));
                sampleTarget=0;captured?.Dispose();captured=null;bool captureClean=await TouchAssistant.Native.WindowSnapshot.ConfirmHostExitAsync();Console.WriteLine($"MEASUREMENT_CAPTURE_RETIRED={captureClean&&!TouchAssistant.Native.Win32.Fault}");
                nint target=window==null?0:WinRT.Interop.WindowNative.GetWindowHandle(window);bool restore=target!=0&&GetForegroundWindow()==target;window?.Close();if(restore&&IsWindow(oldForeground))SetForegroundWindow(oldForeground);Console.WriteLine($"CLEANUP destination={IsWindow(target)}");
                if(a!=0){DestroyWindow(a);colors.Remove(a);}
                if(b!=0){DestroyWindow(b);colors.Remove(b);}
                if(registered)UnregisterClass(cls,inst);
                Console.WriteLine($"CLEANUP sourceA={IsWindow(a)} sourceB={IsWindow(b)}");
                GC.KeepAlive(callback);
            }
        }
    }
}
