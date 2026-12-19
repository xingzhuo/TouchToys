using System.Diagnostics;
using System.Runtime.InteropServices;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Windowing;
using TouchAssistant.Native;
using Windows.Graphics;

namespace TouchToys.DwmSingleHwndFixture;
internal static partial class Program
{
    private static partial class Probe
    {
        internal static bool Production;
        static Win32.RECT NativeRect(RECT r)=>new(){Left=r.L,Top=r.T,Right=r.R,Bottom=r.B};
        static Win32.RECT R(int l,int t,int r,int b)=>new(){Left=l,Top=t,Right=r,Bottom=b};
        static bool Eq(Win32.RECT a,Win32.RECT b)=>a.Left==b.Left&&a.Top==b.Top&&a.Right==b.Right&&a.Bottom==b.Bottom;
        internal static int CheckCrop(){
            try{
                var size=new Win32.SIZE{X=240,Y=160};var full=R(10,20,210,140);
                Check(PanelDwmPreview.TryCrop(full,R(0,0,400,400),size,out var d,out var c)&&Eq(d,full)&&Eq(c,R(0,8,240,152)),"uniform fill center crop");
                Check(PanelDwmPreview.TryCrop(full,R(110,0,400,400),size,out d,out c)&&Eq(d,R(110,20,210,140))&&Eq(c,R(120,8,240,152)),"left viewport crop");
                Check(PanelDwmPreview.TryCrop(full,R(0,0,400,80),size,out d,out c)&&Eq(d,R(10,20,210,80))&&Eq(c,R(0,8,240,80)),"bottom viewport crop");
                Check(!PanelDwmPreview.TryCrop(full,R(210,0,400,400),size,out _,out _),"fully offscreen");
                Check(!PanelDwmPreview.TryCrop(full,R(0,0,400,400),new(),out _,out _),"reject empty source");
                Check(PanelDwmPreview.TryCrop(R(0,0,80,160),R(0,0,100,200),size,out d,out c)&&Eq(c,R(80,0,160,160)),"portrait crop");
                return 0;
            }catch(Exception e){Console.Error.WriteLine(e);return 1;}
        }
        [StructLayout(LayoutKind.Sequential)] struct MSG {public nint H;public uint M;public nuint W;public nint L;public uint T;public POINT P;public uint Private;}
        [DllImport("user32")] static extern int GetMessage(out MSG m,nint hwnd,uint min,uint max);
        [DllImport("user32")] static extern nint DispatchMessage(ref MSG m);
        [DllImport("user32")] static extern bool TranslateMessage(ref MSG m);
        [DllImport("user32")] static extern void PostQuitMessage(int code);
        [DllImport("user32")] static extern bool PostMessage(nint hwnd,uint msg,nuint w,nint l);
        static readonly Proc sourceProc=SourceProc;
        static nint SourceProc(nint h,uint m,nuint w,nint l){
            if(m==0x8001){Paint(h,(uint)w);return 0;}
            if(m==2){PostQuitMessage(0);return 0;}
            return WndProc(h,m,w,l);
        }
        internal static int RunSource(string[] args){
            if(!int.TryParse(args[1],out int x)||!int.TryParse(args[2],out int y)||!int.TryParse(args[3],out int w)||!int.TryParse(args[4],out int h)||w<1||h<1||w>1024||h>1024)return 2;
            string cls="TouchToys.Owned.Dwm.Source."+Environment.ProcessId;var inst=GetModuleHandle(null);var wc=new WC{proc=sourceProc,instance=inst,name=cls};
            if(RegisterClass(ref wc)==0)return 1;
            nint hwnd=CreateWindowEx(0x08000080,cls,"TouchToys synthetic DWM source",0x80000000,x,y,w,h,0,0,inst,0);
            if(hwnd==0)return 1;
            ShowWindow(hwnd,4);Paint(hwnd,Red);Console.WriteLine(hwnd.ToInt64());Console.Out.Flush();
            try{while(GetMessage(out var msg,0,0,0)>0){TranslateMessage(ref msg);DispatchMessage(ref msg);}return 0;}
            finally{if(IsWindow(hwnd))DestroyWindow(hwnd);UnregisterClass(cls,inst);GC.KeepAlive(sourceProc);}
        }
        // Screen-space A/B with a real ScrollViewer and a synthetic source.
        // Only a single scanline inside the owned fixture is sampled; no input,
        // system settings, disk images or production window are involved.
        static async Task CheckScrollSync(nint hwnd,Canvas root,PanelDwmPreview.Source identity,Win32.RECT client,double dpi)
        {
            var content=new Canvas{Width=700,Height=160};
            var card=new Border{Width=180,Height=120,Background=Brush(Green)};
            Canvas.SetLeft(card,210);Canvas.SetTop(card,20);content.Children.Add(card);
            var scroll=new ScrollViewer{Width=460,Height=160,Background=Brush(Dark),Content=content,
                HorizontalScrollMode=ScrollMode.Disabled,VerticalScrollMode=ScrollMode.Disabled,
                HorizontalScrollBarVisibility=ScrollBarVisibility.Hidden,VerticalScrollBarVisibility=ScrollBarVisibility.Hidden};
            Canvas.SetLeft(scroll,20);Canvas.SetTop(scroll,20);root.Children.Add(scroll);
            PanelDwmPreview? preview=null;
            bool queued=false,pendingFrame=false,active=true,synchronous=false;
            int submitted=0,callbackMismatches=0,callbackChecks=0;
            var queue=Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread();
            Win32.RECT Viewport()=>PanelDwmPreview.Intersect(NativeRect(Bounds(scroll,root,dpi)),client);
            Win32.RECT CardRegion()=>NativeRect(Bounds(card,root,dpi,8));
            void Sync(){if(!active||preview==null)return;if(!preview.Update(CardRegion(),Viewport(),255))throw new InvalidOperationException("scroll DWM update");submitted++;}
            void Render(object? sender,object args){if(!pendingFrame)return;pendingFrame=false;CompositionTarget.Rendering-=Render;Sync();}
            void RequestFrame(){if(!active||pendingFrame)return;pendingFrame=true;CompositionTarget.Rendering+=Render;}
            void ViewChanged(object? sender,ScrollViewerViewChangedEventArgs args){
                if(!active)return;
                if(synchronous){
                    Sync();RequestFrame();callbackChecks++;
                    if(!preview!.MatchesPublishedGeometry(CardRegion(),Viewport(),255))callbackMismatches++;
                }else if(!queued){queued=true;queue.TryEnqueue(()=>{queued=false;Sync();});}
            }
            // Capture just the fixture's horizontal center line, not the desktop.
            int SampleError(){
                var p=new POINT{X=0,Y=(int)Math.Round(100*dpi)};
                if(!ClientToScreen(hwnd,ref p))return int.MaxValue;
                using var line=new System.Drawing.Bitmap(client.Width,1);
                using(var g=System.Drawing.Graphics.FromImage(line))g.CopyFromScreen(p.X,p.Y,0,0,new System.Drawing.Size(client.Width,1));
                int green=-1,blue=-1;
                for(int x=0;x<line.Width;x++){
                    var c=line.GetPixel(x,0);uint rgb=(uint)(c.R|(c.G<<8)|(c.B<<16));
                    if(green<0&&Near(rgb,Green))green=x;
                    if(blue<0&&Near(rgb,Blue))blue=x;
                }
                if(green<0||blue<0)return int.MaxValue;
                return Math.Abs(blue-green-(int)Math.Round(8*dpi));
            }
            try{
                await Wait();root.UpdateLayout();await Wait();
                if(scroll.ScrollableWidth<180)throw new InvalidOperationException("scroll fixture extent");
                preview=PanelDwmPreview.Create(hwnd,identity);Check(preview!=null,"scroll fixture native relationship");
                Sync();await Wait();
                Check(SampleError()<=2,"scroll fixture resting alignment");
                scroll.ViewChanged+=ViewChanged;
                var before=new List<int>();var after=new List<int>();int invalid=0;
                foreach(bool mode in new[]{false,true,true,false}){
                    synchronous=mode;scroll.ChangeView(0,null,null,true);await Wait();
                    for(int i=1;i<=36;i++){
                        double offset=i<=18?i*10:(36-i)*10;
                        scroll.ChangeView(offset,null,null,true);
                        if(mode)RequestFrame();
                        await Task.Delay(17);
                        int error=SampleError();if(error==int.MaxValue)invalid++;else (mode?after:before).Add(error);
                    }
                    await Wait();
                }
                before.Sort();after.Sort();
                Check(before.Count>=36&&after.Count>=36,"scroll fixture valid pixel samples");
                Check(callbackChecks>0&&callbackMismatches==0,"same ViewChanged callback geometry agrees");
                Console.WriteLine($"SCROLL_SYNC callbacks={callbackChecks} mismatches={callbackMismatches} submitted={submitted} invalid={invalid} beforeSamples={before.Count} beforeAligned={before.Count(e=>e<=2)} beforeP95Px={before[(int)Math.Ceiling(before.Count*.95)-1]} afterSamples={after.Count} afterAligned={after.Count(e=>e<=2)} afterP95Px={after[(int)Math.Ceiling(after.Count*.95)-1]}");
                Check(SampleError()<=2,"scroll fixture final alignment");
                // Capture two rows in the same screen copy on a TEST-ONLY worker
                // while the UI sweeps rapidly, including reversals. The upper
                // green marker is above the native inset, independent of blue.
                List<(int FrameX,int ThumbnailX)> SampleMotion(CancellationToken stop)
                {
                    var p=new POINT{X=0,Y=(int)Math.Round(44*dpi)};
                    if(!ClientToScreen(hwnd,ref p))throw new InvalidOperationException("scroll sample origin");
                    int lower=(int)Math.Round(100*dpi)-(int)Math.Round(44*dpi);
                    using var pixels=new System.Drawing.Bitmap(client.Width,lower+1);
                    using var g=System.Drawing.Graphics.FromImage(pixels);
                    var samples=new List<(int,int)>();(int,int) last=(-1,-1);
                    while(!stop.IsCancellationRequested){
                        bool Own(int x,int y){var hit=WindowFromPoint(new POINT{X=p.X+x,Y=p.Y+y});return hit==hwnd||GetAncestor(hit,2)==hwnd;}
                        if(!Own(2,0)||!Own(client.Width/2,0)||!Own(client.Width-3,0)||
                            !Own(2,lower)||!Own(client.Width/2,lower)||!Own(client.Width-3,lower)){Thread.Sleep(2);continue;}
                        g.CopyFromScreen(p.X,p.Y,0,0,pixels.Size);
                        int frame=-1,thumb=-1;
                        for(int x=0;x<pixels.Width&&(frame<0||thumb<0);x++){
                            if(frame<0){var c=pixels.GetPixel(x,0);if(Near((uint)(c.R|(c.G<<8)|(c.B<<16)),Green))frame=x;}
                            if(thumb<0){var c=pixels.GetPixel(x,lower);if(Near((uint)(c.R|(c.G<<8)|(c.B<<16)),Blue))thumb=x;}
                        }
                        if(frame>=0&&thumb>=0&&(frame,thumb)!=last){last=(frame,thumb);samples.Add(last);}
                        Thread.Sleep(1);
                    }
                    return samples;
                }
                var slowQueue=new List<int>();var direct=new List<int>();
                int expected=(int)Math.Round(8*dpi),startedModes=0;
                foreach(bool mode in new[]{false,true,true,false}){
                    synchronous=mode;scroll.ChangeView(0,null,null,true);await Wait();
                    using var stop=new CancellationTokenSource();
                    var worker=Task.Run(()=>SampleMotion(stop.Token));
                    try{
                        for(int i=1;i<=72;i++){
                            int phase=i%12;
                            double offset=(phase<=6?phase:12-phase)*(i/12%2==0?30:20);
                            scroll.ChangeView(offset,null,null,true);
                            if(mode)RequestFrame();
                            await Task.Delay(i%3==0?17:i%3==1?7:11);
                        }
                        await Task.Delay(40);
                    }finally{stop.Cancel();}
                    var pairs=await worker;startedModes++;
                    foreach(var pair in pairs)(mode?direct:slowQueue).Add(Math.Abs(pair.ThumbnailX-pair.FrameX-expected));
                    Console.WriteLine($"SCROLL_PHASE mode={(mode?"direct":"queue")} uniquePairs={pairs.Count} aligned={pairs.Count(p=>Math.Abs(p.ThumbnailX-p.FrameX-expected)<=2)}");
                }
                slowQueue.Sort();direct.Sort();
                Check(startedModes==4&&slowQueue.Count>=30&&direct.Count>=30,"scroll phase distinct motion samples");
                int P95(List<int> a)=>a[(int)Math.Ceiling(a.Count*.95)-1];
                Console.WriteLine($"SCROLL_PHASE_RESULT queueSamples={slowQueue.Count} queueAligned={slowQueue.Count(e=>e<=2)} queueP95Px={P95(slowQueue)} queueMaxPx={slowQueue[^1]} directSamples={direct.Count} directAligned={direct.Count(e=>e<=2)} directP95Px={P95(direct)} directMaxPx={direct[^1]}");
                Check(callbackMismatches==0,"high-speed same-callback geometry agrees");
                Check(SampleError()<=2,"high-speed final alignment");
            }finally{
                active=false;scroll.ViewChanged-=ViewChanged;if(pendingFrame){pendingFrame=false;CompositionTarget.Rendering-=Render;}
                preview?.Dispose();root.Children.Remove(scroll);await Wait();
                Check(preview==null||preview.ReleaseConfirmed,"scroll fixture release confirmed");
            }
        }
        internal static async Task RunProduction(){
            Check(CheckCrop()==0,"production crop checks");
            Window? window=null;Process? source=null;PanelDwmPreview? preview=null;nint sh=0,hwnd=0;
            var oldFg=GetForegroundWindow();
            try{
                var root=new Canvas{Background=Brush(Dark)};
                var card=Card(root,24,24,Dark,out var img,out _);
                window=new Window{Title="TouchToys production direct relationship fixture",Content=root,ExtendsContentIntoTitleBar=true};
                hwnd=WinRT.Interop.WindowNative.GetWindowHandle(window);
                var aw=window.AppWindow;((OverlappedPresenter)aw.Presenter).SetBorderAndTitleBar(false,false);
                var area=DisplayArea.Primary.WorkArea;double dpi=GetDpiForWindow(hwnd)/96d;int px(double d)=>(int)Math.Round(d*dpi);
                int w=px(510),h=px(230),x=area.X+Math.Max(0,(area.Width-w)/2),y=area.Y+Math.Max(0,(area.Height-h)/2);
                if(area.Width<w||area.Height<h)throw new InvalidOperationException("fixture fit");
                var psi=new ProcessStartInfo(Environment.ProcessPath!){UseShellExecute=false,RedirectStandardOutput=true,CreateNoWindow=true};
                foreach(var a in new[]{"--panel-dwm-source",x.ToString(),y.ToString(),px(240).ToString(),px(160).ToString()})psi.ArgumentList.Add(a);
                source=Process.Start(psi)??throw new InvalidOperationException("source start");
                string? raw=await source.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(5));
                if(!long.TryParse(raw,out var v))throw new InvalidOperationException("source handle");sh=(nint)v;
                var identity=PanelDwmPreview.Source.Capture(sh);
                Check(identity.Process==(uint)source.Id&&identity.DirectEligible,"external owned synthetic source identity");
                aw.MoveAndResize(new RectInt32(x,y,w,h));window.Activate();
                Check(SetWindowPos(hwnd,-1,x,y,w,h,SWP_NOACTIVATE|SWP_SHOWWINDOW),"target topmost");await Task.Delay(450);root.UpdateLayout();
                Check(SetWindowPos(hwnd,-1,x,y,w,h,SWP_NOACTIVATE|SWP_SHOWWINDOW),"target reasserted");await Wait();
                dpi=root.XamlRoot.RasterizationScale;
                var full=NativeRect(Bounds(img,root,dpi,8));
                Check(PanelDwmPreview.GetClientRect(hwnd,out var client),"owned destination client");
                Check(PanelDwmPreview.Create(hwnd,PanelDwmPreview.Source.Capture(hwnd))==null,"reject own source");
                preview=PanelDwmPreview.Create(hwnd,identity);Check(preview!=null,"production helper binds existing owned target");
                Check(preview!.Update(full,client,255),"publish inset");
                await Wait();int cx=(full.Left+full.Right)/2,cy=(full.Top+full.Bottom)/2;
                var outer=Bounds(img,root,dpi);
                Check(Near(Sample(hwnd,cx,cy),Red)&&Near(Sample(hwnd,outer.L+2,outer.T+2),Dark),"live center and inset corner");
                Check(PostMessage(sh,0x8001,Blue,0),"owned synthetic source changes");await Wait();
                Check(Near(Sample(hwnd,cx,cy),Blue),"live change without capture or re-register");
                var clipped=R(cx,client.Top,client.Right,client.Bottom);
                Check(preview.Update(full,clipped,255),"viewport clip");await Wait();
                Check(Near(Sample(hwnd,full.Left+2,cy),Dark)&&Near(Sample(hwnd,full.Right-3,cy),Blue),"actual viewport crop clears outside");
                ((TranslateTransform)card.RenderTransform).Y=10;
                var moved=NativeRect(Bounds(img,root,dpi,8));Check(preview.Update(moved,client,255),"card transform update");await Wait();
                Check(Near(Sample(hwnd,(moved.Left+moved.Right)/2,(moved.Top+moved.Bottom)/2),Blue),"moved live thumbnail");
                Check(preview.Update(moved,client,128),"individual opacity");await Wait();
                var blend=Sample(hwnd,(moved.Left+moved.Right)/2,(moved.Top+moved.Bottom)/2);
                Check(!Near(blend,Dark)&&!Near(blend,Blue),"opacity blend");
                preview.Dispose();Check(preview.ReleaseConfirmed&&!preview.Live,"checked unregistration");preview=null;await Wait();
                Check(Near(Sample(hwnd,cx,cy),Dark),"no stale pixels");
                await CheckScrollSync(hwnd,root,identity,client,dpi);
                preview=PanelDwmPreview.Create(hwnd,identity);Check(preview!=null&&preview.Update(moved,client,255),"re-register");
                Check(PostMessage(sh,0x10,0,0),"close owned source");await source.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5));
                Check(!identity.Current&&!preview!.RefreshSource(),"destroyed source rejected");
                preview!.Dispose();Console.WriteLine($"SOURCE_GONE hide=0x{preview.HideResult:X8} release=0x{preview.ReleaseResult:X8} current={identity.Current}");Check(preview.ReleaseConfirmed,"release after source destruction");preview=null;await Wait();Check(Near(Sample(hwnd,(moved.Left+moved.Right)/2,(moved.Top+moved.Bottom)/2),Dark),"source destruction leaves no stale preview");
                Console.WriteLine($"PRODUCTION_PANEL_DWM_DONE checks={checks}");
            }finally{
                preview?.Dispose();if(source!=null){if(!source.HasExited&&sh!=0)PostMessage(sh,0x10,0,0);try{await source.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(3));}catch(TimeoutException){source.Kill();await source.WaitForExitAsync();}source.Dispose();}
                bool restore=hwnd!=0&&GetForegroundWindow()==hwnd;window?.Close();if(restore&&IsWindow(oldFg))SetForegroundWindow(oldFg);
                Console.WriteLine($"CLEANUP target={IsWindow(hwnd)} source={IsWindow(sh)} graphicsFault={Win32.Fault}");
            }
        }
    }
}
