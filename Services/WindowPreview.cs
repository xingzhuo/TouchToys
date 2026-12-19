using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;

namespace TouchAssistant.Services;

// Capture a thumbnail once on reveal. Unlike an external DWM layer, the Image is
// part of the scrolling visual tree, including overscroll, clipping and icon overlays.
internal static class WindowPreview
{
    [DllImport("user32")] private static extern bool PrintWindow(nint hwnd, nint dc, uint flags);
    [DllImport("user32")] private static extern bool IsHungAppWindow(nint hwnd);
    private static bool bypassDecodedReuseForTest;
    private static readonly Core.AsyncWorkLifetime hostWork=new();
    private static readonly CancellationTokenSource hostStop=new();
    internal static void BeginHostExit(){hostWork.Close();hostStop.Cancel();trimGeneration++;}
    internal static async Task<bool> ConfirmHostExitAsync(){
        BeginHostExit();bool clean=true;try{await hostWork.Close().WaitAsync(TimeSpan.FromSeconds(3));}catch(TimeoutException){clean=false;}
        ClearCache();warmingByWindow.Clear();settingsWindow=null;settingsPreview=null;settingsCapture=null;Prepared=null;return clean;
    }
    private static readonly SemaphoreSlim gate = new(RuntimeInformation.ProcessArchitecture == Architecture.Arm64 ? 1 : 2);
    private static readonly System.Collections.Generic.Dictionary<nint, (uint Pid, byte[] Png,long Time,int Edge)> cache = new();
    private static readonly System.Collections.Generic.Dictionary<nint,(uint Pid,ImageSource Image)> decoded=new();
    private static readonly Core.OwnerSingleFlight<nint,(uint Pid,byte[] Png),ImageSource> decoding=new();
    private static Microsoft.UI.Xaml.Window? settingsWindow;
    private static RenderTargetBitmap? settingsPreview;
    private static Task<ImageSource?>? settingsCapture;
    internal static void RegisterSettings(Microsoft.UI.Xaml.Window window)
    {
        if(hostWork.Closed)return;settingsWindow = window;
        window.Activated += async (_, _) => await CaptureSettings();
        window.Closed += (_, _) => { if(ReferenceEquals(settingsWindow,window)){settingsWindow = null; settingsPreview = null; settingsCapture=null;} };
    }
    private static Task<ImageSource?> CaptureSettings()
    {
        if(hostWork.Closed)return Task.FromResult<ImageSource?>(null);
        if (settingsCapture is { IsCompleted: false }) return settingsCapture;
        return settingsCapture = CaptureSettingsCore();
    }
    private static async Task<ImageSource?> CaptureSettingsCore()
    {
        using var work=hostWork.Enter();if(work==null)return null;
        var window = settingsWindow;
        if (window == null || window.Content is not Microsoft.UI.Xaml.FrameworkElement { IsLoaded:true } || !Native.Win32.IsWindowVisible(UI.Ui.Handle(window)) || WindowCatalog.Minimized(UI.Ui.Handle(window))) return settingsPreview;
        try {
            var bitmap = new RenderTargetBitmap();
            await bitmap.RenderAsync(window.Content, 480, 0);
            if (!hostWork.Closed&&ReferenceEquals(window, settingsWindow) && bitmap.PixelWidth > 0 && bitmap.PixelHeight > 0) settingsPreview = bitmap;
        } catch (Exception error) when(error.HResult==unchecked((int)0x80004004)) { /* A hidden/closed XAML root cancels rendering; retain the last thumbnail. */ }
        catch (Exception error) { Diagnostics.Error(error, "WindowPreview.Settings"); }
        return settingsPreview;
    }
    internal static event Action<nint>? Prepared;
    private static Task warming=Task.CompletedTask;
    private static CancellationTokenSource? warmCancellation;
    private static readonly System.Collections.Generic.Dictionary<nint,Task> warmingByWindow=new();
    // Round physical card dimensions up to a cache tier, keeping the existing
    // 480px quality ceiling and avoiding undersampling below that ceiling.
#if DEBUG
    internal static bool DebugFixedPreviewResolution;
#endif
    internal static int CaptureEdge(double width,double height,double scale)
    {
#if DEBUG
        if(DebugFixedPreviewResolution)return 480;
#endif
        double pixels=Math.Max(width,height)*scale;
        if(!double.IsFinite(pixels)||pixels<=0)return 480;
        return (int)Math.Clamp(Math.Ceiling(pixels/32)*32,192,480);
    }
    internal static (int Width,int Height) CaptureSize(double aspect,int edge)
    {
        if(!double.IsFinite(aspect)||aspect<=0)aspect=16d/9;
        edge=Math.Clamp(edge,192,480);
        return (Math.Max(1,(int)Math.Ceiling(edge*Math.Min(1,aspect))),Math.Max(1,(int)Math.Ceiling(edge/Math.Max(1,aspect))));
    }
#if DEBUG
    internal static object DebugResolutionStats()=>new{
        Count=cache.Count,RequestedEdges=cache.Values.Select(x=>x.Edge).OrderBy(x=>x).ToArray(),
        PngBytes=cache.Values.Sum(x=>(long)x.Png.Length),Pixels=cache.Values.Sum(x=>x.Png.Length>=24?(long)System.Buffers.Binary.BinaryPrimitives.ReadInt32BigEndian(x.Png.AsSpan(16,4))*System.Buffers.Binary.BinaryPrimitives.ReadInt32BigEndian(x.Png.AsSpan(20,4)):0L)
    };
#endif
    internal static Task Prewarm(bool overview,(RunningWindow Item,int Edge)[]? sources=null)
    {
        if(hostWork.Closed)return Task.CompletedTask;trimGeneration++;
        if(!warming.IsCompleted)return warming;
        var cancellation=CancellationTokenSource.CreateLinkedTokenSource(hostStop.Token);warmCancellation=cancellation;
        return warming=WarmCore(overview,sources,cancellation);
    }
    internal static void CancelPrewarm(Task? owner){if(owner!=null&&ReferenceEquals(owner,warming))warmCancellation?.Cancel();}
    private static async Task WarmCore(bool overview,(RunningWindow Item,int Edge)[]? sources,CancellationTokenSource cancellation)
    {
        using var work=hostWork.Enter();using var owner=cancellation;var token=owner.Token;
        if(work==null){if(ReferenceEquals(warmCancellation,owner))warmCancellation=null;return;}
        var pending=new System.Collections.Generic.Dictionary<nint,TaskCompletionSource<bool>>();
        Native.DwmThumbnail? host=null;
        try{
            var items=(sources??(overview?WindowCatalog.Read():WindowCatalog.ReadStageTasks()).Select(item=>(Item:item,Edge:480)).ToArray()).Where(entry=>{var identity=Native.WindowPreviewIdentity.Capture(entry.Item.Handle);return identity.Available&&identity.Process!=(uint)Environment.ProcessId;}).Take(overview?8:5).DistinctBy(entry=>entry.Item.Handle).ToArray();
            // Publish every selected source before the first await. Visible cards can
            // join their own warm-up instead of launching a duplicate WGC capture.
            foreach(var (item,edge) in items){
                if(hostWork.Closed||token.IsCancellationRequested)return;
                if(IsFresh(item.Handle,edge))continue;
                var completion=new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
                warmingByWindow[item.Handle]=completion.Task;pending[item.Handle]=completion;
            }
            foreach(var (item,edge) in items){
                if(hostWork.Closed||token.IsCancellationRequested)return;
                if(IsFresh(item.Handle,edge)){
                    var ready=await CachedAsync(item.Handle);
                    if(ready!=null&&!hostWork.Closed&&!token.IsCancellationRequested)Prepared?.Invoke(item.Handle);
                    continue;
                }
                if(!pending.TryGetValue(item.Handle,out var completion))continue;
                try{host=await WarmOneAsync(item,edge,host,token);}
                finally{
                    completion.TrySetResult(true);pending.Remove(item.Handle);
                    if(warmingByWindow.TryGetValue(item.Handle,out var current)&&ReferenceEquals(current,completion.Task))warmingByWindow.Remove(item.Handle);
                }
            }
        }finally{
            try{host?.Dispose();}
            finally{
                if(ReferenceEquals(warmCancellation,owner))warmCancellation=null;
                foreach(var entry in pending){
                    entry.Value.TrySetResult(true);
                    if(warmingByWindow.TryGetValue(entry.Key,out var current)&&ReferenceEquals(current,entry.Value.Task))warmingByWindow.Remove(entry.Key);
                }
            }
        }
    }
    private static async Task<Native.DwmThumbnail?> WarmOneAsync(RunningWindow item,int edge,Native.DwmThumbnail? host,CancellationToken token)
    {
        var identity=Native.WindowPreviewIdentity.Capture(item.Handle);
        if(hostWork.Closed||token.IsCancellationRequested||!identity.Available||identity.Process==(uint)Environment.ProcessId)return host;
        try{
            if(host==null)host=Native.DwmThumbnail.Create(item.Handle);
            else if(!host.Retarget(item.Handle)){host.Dispose();host=null;host=Native.DwmThumbnail.Create(item.Handle);}
            if(host==null)return null;
            double aspect=WindowCatalog.Aspect(item.Handle);
            var size=CaptureSize(aspect,edge);host.PrepareOffscreen(size.Width,size.Height);
            using var timeout=CancellationTokenSource.CreateLinkedTokenSource(token);timeout.CancelAfter(650);
            var bytes=await Native.WindowSnapshot.Capture(host.Handle,timeout.Token);
            if(bytes!=null&&!hostWork.Closed&&!token.IsCancellationRequested&&identity.Available){
                Store(item.Handle,bytes,edge);await CachedAsync(item.Handle);
                if(!hostWork.Closed&&!token.IsCancellationRequested&&identity.Available)Prepared?.Invoke(item.Handle);
            }
        }catch(OperationCanceledException){}catch(Exception error){Diagnostics.Error(error,"WindowPreview.Prewarm");}
        return host;
    }
    internal static bool IsWarming(nint hwnd)=>warmingByWindow.TryGetValue(hwnd,out var pending)&&!pending.IsCompleted;
    internal static async Task<bool> WaitForWarmAsync(nint hwnd,CancellationToken token,int edge=480)
    {
        if(!warmingByWindow.TryGetValue(hwnd,out var pending))return false;
        await pending.WaitAsync(token);return IsFresh(hwnd,edge);
    }
    internal static Task PendingWarm=>warming;
    internal static int PendingWarmSourceCount=>warmingByWindow.Count;
    private static int trimGeneration;
    internal static void BeginPanel(){if(!hostWork.Closed)trimGeneration++;}
    internal static bool HostExitStarted=>hostWork.Closed;
    internal static void TrimWhenIdle(){if(hostWork.Closed||(cache.Count==0&&decoded.Count==0&&warming.IsCompleted))return;int stamp=++trimGeneration;_=TrimLater(stamp);}
    private static async Task TrimLater(int stamp){
        using var work=hostWork.Enter();if(work==null)return;
        try{await Task.Delay(5000,hostStop.Token);}catch(OperationCanceledException){return;}
        // Allow a bounded in-flight prewarm to finish, but do not clear a
        // new panel's active cache after a reopen.
        try{await warming;}catch{}
        if(hostWork.Closed||stamp!=trimGeneration)return;
        decoded.Clear();decoding.Clear();
        long now=Environment.TickCount64;
        foreach(var entry in cache.ToArray()){
            Native.Win32.GetWindowThreadProcessId(entry.Key,out uint pid);
            if(pid!=entry.Value.Pid||(!WindowCatalog.Minimized(entry.Key)&&now-entry.Value.Time>=5000))
                cache.Remove(entry.Key);
        }
    }
    public static void ClearCache(){cache.Clear();decoded.Clear();decoding.Clear();}
    internal static ImageSource? Cached(nint hwnd){Native.Win32.GetWindowThreadProcessId(hwnd,out uint pid);return decoded.TryGetValue(hwnd,out var value)&&value.Pid==pid?value.Image:null;}
    internal static bool IsFresh(nint hwnd,int edge=480)
    {
        Native.Win32.GetWindowThreadProcessId(hwnd,out uint pid);
        return cache.TryGetValue(hwnd,out var saved)&&saved.Pid==pid&&saved.Edge>=edge&&(WindowCatalog.Minimized(hwnd)||Environment.TickCount64-saved.Time<15000);
    }
    internal static void Store(nint hwnd,byte[] png,int edge=480)
    {
        if(hostWork.Closed)return;
        Native.Win32.GetWindowThreadProcessId(hwnd,out uint pid);
        if(cache.Count>=24&&!cache.ContainsKey(hwnd)){var oldest=cache.MinBy(pair=>pair.Value.Time).Key;cache.Remove(oldest);decoded.Remove(oldest);decoding.Remove(oldest);}
        if(cache.TryGetValue(hwnd,out var existing)&&existing.Pid==pid&&existing.Edge>edge&&IsFresh(hwnd,existing.Edge))return;
        decoded.Remove(hwnd);decoding.Remove(hwnd);
        cache[hwnd]=(pid,png,Environment.TickCount64,Math.Clamp(edge,192,480));
    }
    internal static async Task<ImageSource?> CachedAsync(nint hwnd)
    {
        using var work=hostWork.Enter();if(work==null)return null;
        Native.Win32.GetWindowThreadProcessId(hwnd,out uint pid);
        if(decoded.TryGetValue(hwnd,out var ready)&&ready.Pid==pid)return ready.Image;
        if(!cache.TryGetValue(hwnd,out var saved)||saved.Pid!=pid)return null;
        var result=await decoding.Join(hwnd,(pid,saved.Png),()=>DecodeAsync(saved.Png),image=>{
            if(hostWork.Closed||image==null||!cache.TryGetValue(hwnd,out var current)||current.Pid!=pid||!ReferenceEquals(current.Png,saved.Png))return null;
            Native.Win32.GetWindowThreadProcessId(hwnd,out uint owner);
            if(owner!=pid)return null;
            decoded[hwnd]=(pid,image);return image;
        });
        if(hostWork.Closed||result==null||!decoded.TryGetValue(hwnd,out var published)||!ReferenceEquals(published.Image,result))return null;
        Native.Win32.GetWindowThreadProcessId(hwnd,out uint livePid);
        return livePid==pid?result:null;
    }
    private static async Task<ImageSource?> DecodeAsync(byte[] png)
    {
        using var memory=new MemoryStream(png);using var stream=memory.AsRandomAccessStream();
        var image=new BitmapImage();await image.SetSourceAsync(stream);return image;
    }
    private static async Task<byte[]?> ReadBytes(nint hwnd,CancellationToken token)
    {
        Native.Win32.GetWindowThreadProcessId(hwnd,out uint pid);
        cache.TryGetValue(hwnd,out var saved);byte[]? bytes=saved.Pid==pid?saved.Png:null;
        if(!WindowCatalog.Minimized(hwnd)&&(bytes==null||Environment.TickCount64-saved.Time>15000)&&await gate.WaitAsync(0,token)){
            try{
                var actual=hostWork.Enter();if(actual==null){gate.Release();return bytes;}
                var capture=Task.Run(()=>{try{return hostWork.Closed?null:Capture(hwnd);}finally{gate.Release();actual.Dispose();}});
                var fresh=await capture.WaitAsync(TimeSpan.FromSeconds(2),token);
                if(fresh!=null&&!token.IsCancellationRequested){bytes=fresh;Store(hwnd,fresh);}
            }catch(OperationCanceledException){throw;}catch{}
        }
        return bytes;
    }
    public static async Task<ImageSource?> LoadAsync(nint hwnd, CancellationToken token)
    {
        using var work=hostWork.Enter();if(work==null)return null;
        using var linked=CancellationTokenSource.CreateLinkedTokenSource(token,hostStop.Token);token=linked.Token;
        try
        {
            if (settingsWindow != null && hwnd == UI.Ui.Handle(settingsWindow)) return token.IsCancellationRequested ? null : await CaptureSettings();
            byte[]? png=await ReadBytes(hwnd,token);
            if (png == null || token.IsCancellationRequested) return null;
            // Prewarm and visible cards share one decoded image for the same snapshot.
            if(!bypassDecodedReuseForTest&&cache.TryGetValue(hwnd,out var saved)&&ReferenceEquals(saved.Png,png)){
                var ready=await CachedAsync(hwnd);return token.IsCancellationRequested?null:ready;
            }
            using var memory = new MemoryStream(png); using var stream = memory.AsRandomAccessStream();
            var image = new BitmapImage(); await image.SetSourceAsync(stream); return token.IsCancellationRequested?null:image;
        }
        catch { return null; }
    }
    internal static async Task<object> CheckReuseAsync(Microsoft.UI.Xaml.Window owner)
    {
        var handle=UI.Ui.Handle(owner);using var bitmap=new Bitmap(480,320);using(var graphics=Graphics.FromImage(bitmap))graphics.Clear(Color.CornflowerBlue);using var stream=new MemoryStream();bitmap.Save(stream,ImageFormat.Png);byte[] png=stream.ToArray();
        async Task<object> Measure(bool baseline){ClearCache();Store(handle,png);_=await CachedAsync(handle);bypassDecodedReuseForTest=baseline;var seen=new System.Collections.Generic.HashSet<ImageSource>(System.Collections.Generic.ReferenceEqualityComparer.Instance);long allocated=GC.GetTotalAllocatedBytes(true);var watch=System.Diagnostics.Stopwatch.StartNew();for(int i=0;i<100;i++){var image=await LoadAsync(handle,CancellationToken.None);if(image==null)throw new InvalidOperationException("缩略图加载失败");seen.Add(image);}if(seen.Count!=(baseline?100:1))throw new InvalidOperationException("解码图像复用数量错误");return new{Baseline=baseline,Loads=100,DistinctDecodedImages=seen.Count,ElapsedMilliseconds=watch.Elapsed.TotalMilliseconds,ManagedAllocatedBytes=GC.GetTotalAllocatedBytes(true)-allocated};}
        try{
            var before=await Measure(true);var after=await Measure(false);var previous=Cached(handle);Store(handle,(byte[])png.Clone());var fresh=await LoadAsync(handle,CancellationToken.None);if(fresh==null||ReferenceEquals(fresh,previous))throw new InvalidOperationException("缩略图内容更新后仍使用旧缓存");
            using var canceled=new CancellationTokenSource();canceled.Cancel();if(await LoadAsync(handle,canceled.Token)!=null)throw new InvalidOperationException("取消后仍返回缩略图");
            Store(handle,png,224);
            // An existing fresh high-resolution snapshot is never downgraded.
            if(!IsFresh(handle,480))throw new InvalidOperationException("Fresh higher resolution cache was downgraded");
            ClearCache();Store(handle,png,224);
            if(!IsFresh(handle,224)||IsFresh(handle,480))throw new InvalidOperationException("Low-resolution cache incorrectly satisfies a larger request");
            Store(handle,png,480);
            if(!IsFresh(handle,480))throw new InvalidOperationException("Higher resolution cache upgrade failed");
            ClearCache();if(Cached(handle)!=null)throw new InvalidOperationException("缩略图缓存未清空");return new{Before=before,After=after,Invalidation="PASS",Cancellation="PASS",Clear="PASS",ResolutionUpgrade="PASS",Limit="Synthetic 480x320 snapshot; elapsed/managed allocation include UI runtime activity, not an end-to-end card benchmark"};
        }finally{bypassDecodedReuseForTest=false;ClearCache();}
    }
    internal static bool HasSettingsCaptureReference=>settingsWindow!=null||settingsPreview!=null||settingsCapture!=null;
    private static byte[]? Capture(nint hwnd)
    {
        if (IsHungAppWindow(hwnd) || !Native.Win32.GetWindowRect(hwnd, out var r) || r.Width <= 0 || r.Height <= 0 || r.Width > 8192 || r.Height > 8192 || (long)r.Width * r.Height > 12_000_000) return null;
        using var source = new Bitmap(r.Width, r.Height, PixelFormat.Format32bppRgb);
        using (var graphics = Graphics.FromImage(source))
        {
            nint dc = graphics.GetHdc(); try { if (!PrintWindow(hwnd, dc, 2)) return null; } finally { graphics.ReleaseHdc(dc); }
        }
        double scale = Math.Min(1, 480d / Math.Max(r.Width, r.Height));
        int width = Math.Max(1, (int)(r.Width * scale)), height = Math.Max(1, (int)(r.Height * scale));
        using var small = new Bitmap(source, new Size(width, height));
        // Some GPU windows report successful PrintWindow but return a black frame.
        bool blank = true;
        for (int gy = 1; gy < 8 && blank; gy++) for (int gx = 1; gx < 8; gx++)
        { var pixel = small.GetPixel(gx * (width - 1) / 8, gy * (height - 1) / 8); if (pixel.R > 12 || pixel.G > 12 || pixel.B > 12) { blank = false; break; } }
        if (blank) return null;
        using var output = new MemoryStream(); small.Save(output, ImageFormat.Png); return output.ToArray();
    }
}
