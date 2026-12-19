using System;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Windows.Graphics.Capture;
using Windows.Graphics.DirectX;
using Windows.Graphics.DirectX.Direct3D11;
using Windows.Graphics.Imaging;
using Windows.Storage.Streams;
namespace TouchAssistant.Native;

// One bounded frame from our offscreen thumbnail host; no desktop overlay or
// continuously running capture sessions. The source app is never restored.
internal static class WindowSnapshot
{
    [DllImport("d3d11")]private static extern int D3D11CreateDevice(nint adapter,uint driver,nint software,uint flags,nint levels,uint count,uint sdk,out nint device,out uint level,out nint context);
    [DllImport("d3d11")]private static extern int CreateDirect3D11DeviceFromDXGIDevice(nint dxgi,out nint device);
    [DllImport("combase",CharSet=CharSet.Unicode)]private static extern int WindowsCreateString(string text,int length,out nint value);
    [DllImport("combase")]private static extern int WindowsDeleteString(nint value);
    [DllImport("combase")]private static extern int RoGetActivationFactory(nint name,ref Guid iid,[MarshalAs(UnmanagedType.Interface)]out ICaptureInterop factory);
    [ComImport,Guid("3628E81B-3CAC-4C60-B7F4-23CE0E0C3356"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface ICaptureInterop {nint CreateForWindow(nint window,ref Guid iid);nint CreateForMonitor(nint monitor,ref Guid iid);}
    private static IDirect3DDevice? device;
    private static readonly SemaphoreSlim captureGate=new(1,1);
    private static int captures,pendingCaptures,generation;
    private static IDirect3DDevice Device()
    {
        if(device!=null)return device;
        nint native=0,context=0,dxgi=0,inspectable=0;
        try{
            Marshal.ThrowExceptionForHR(D3D11CreateDevice(0,1,0,0x20,0,0,7,out native,out _,out context));
            var iid=new Guid("54EC77FA-1377-44E6-8C32-88FD5F44C84C");Marshal.ThrowExceptionForHR(Marshal.QueryInterface(native,ref iid,out dxgi));
            Marshal.ThrowExceptionForHR(CreateDirect3D11DeviceFromDXGIDevice(dxgi,out inspectable));
            return device=WinRT.MarshalInterface<IDirect3DDevice>.FromAbi(inspectable);
        }finally{if(inspectable!=0)Marshal.Release(inspectable);if(dxgi!=0)Marshal.Release(dxgi);if(context!=0)Marshal.Release(context);if(native!=0)Marshal.Release(native);}
    }
    private static GraphicsCaptureItem Item(nint hwnd)
    {
        const string name="Windows.Graphics.Capture.GraphicsCaptureItem";nint text=0,item=0;ICaptureInterop? factory=null;
        try{Marshal.ThrowExceptionForHR(WindowsCreateString(name,name.Length,out text));var iid=typeof(ICaptureInterop).GUID;Marshal.ThrowExceptionForHR(RoGetActivationFactory(text,ref iid,out factory));
            var itemId=new Guid("79C3F95B-31F7-4EC2-A464-632EF5D30760");item=factory.CreateForWindow(hwnd,ref itemId);return WinRT.MarshalInspectable<GraphicsCaptureItem>.FromAbi(item);
        }finally{if(item!=0)Marshal.Release(item);if(factory!=null)Marshal.ReleaseComObject(factory);if(text!=0)WindowsDeleteString(text);}
    }
    private static readonly Core.AsyncWorkLifetime hostWork=new();
    private static readonly CancellationTokenSource hostStop=new();
    internal static void BeginHostExit(){hostWork.Close();hostStop.Cancel();Interlocked.Increment(ref generation);}
    internal static async Task<bool> ConfirmHostExitAsync(){
        BeginHostExit();try{await hostWork.Close().WaitAsync(TimeSpan.FromSeconds(3));}catch(TimeoutException){return false;}
        if(Volatile.Read(ref captures)!=0||Volatile.Read(ref pendingCaptures)!=0)return false;
        if(!await captureGate.WaitAsync(TimeSpan.FromSeconds(1)))return false;
        try{Dispose();return device==null;}catch(Exception error){Services.Diagnostics.Error(error,"WindowSnapshot.Exit");return false;}
        finally{captureGate.Release();}
    }
    internal static async Task<byte[]?> Capture(nint hwnd,CancellationToken token)
    {
        using var work=hostWork.Enter();if(work==null)return null;
        using var linked=CancellationTokenSource.CreateLinkedTokenSource(token,hostStop.Token);
        Interlocked.Increment(ref pendingCaptures);Interlocked.Increment(ref generation);bool entered=false;
        try{
            await captureGate.WaitAsync(linked.Token);entered=true;
            Interlocked.Decrement(ref pendingCaptures);Interlocked.Increment(ref captures);
            try{return await CaptureCore(hwnd,linked.Token);}
            finally{
                Interlocked.Decrement(ref captures);captureGate.Release();
                if(Volatile.Read(ref captures)==0&&Volatile.Read(ref pendingCaptures)==0&&!hostWork.Closed)_=ReleaseIdle(Volatile.Read(ref generation));
            }
        }finally{
            if(!entered){
                Interlocked.Decrement(ref pendingCaptures);
                if(Volatile.Read(ref captures)==0&&Volatile.Read(ref pendingCaptures)==0&&!hostWork.Closed)_=ReleaseIdle(Volatile.Read(ref generation));
            }
        }
    }
    private static async Task ReleaseIdle(int stamp)
    {
        using var work=hostWork.Enter();if(work==null)return;
        try{await Task.Delay(3000,hostStop.Token);}catch(OperationCanceledException){return;}
        try{await captureGate.WaitAsync(hostStop.Token);}catch(OperationCanceledException){return;}
        try{
            if(!hostWork.Closed&&Volatile.Read(ref captures)==0&&Volatile.Read(ref pendingCaptures)==0&&stamp==Volatile.Read(ref generation)){
                try{Dispose();}catch(Exception error){Services.Diagnostics.Error(error,"WindowSnapshot.IdleRelease");}
            }
        }finally{captureGate.Release();}
    }
    internal static bool HasDevice=>device!=null;
    private static async Task<byte[]?> CaptureCore(nint hwnd,CancellationToken token)
    {
        token.ThrowIfCancellationRequested();if(!GraphicsCaptureSession.IsSupported())return null;
        using var bitmap=await CaptureBitmap(hwnd,token);
        if(bitmap==null)return null;
        token.ThrowIfCancellationRequested();
        // CPU encoding needs no live frame pool or capture session.
        using var stream=new InMemoryRandomAccessStream();var encoder=await BitmapEncoder.CreateAsync(BitmapEncoder.PngEncoderId,stream);token.ThrowIfCancellationRequested();encoder.SetSoftwareBitmap(bitmap);await encoder.FlushAsync();
        token.ThrowIfCancellationRequested();stream.Seek(0);using var reader=new DataReader(stream);await reader.LoadAsync((uint)stream.Size);token.ThrowIfCancellationRequested();var bytes=new byte[(int)stream.Size];reader.ReadBytes(bytes);return bytes;
    }
    private static async Task<SoftwareBitmap?> CaptureBitmap(nint hwnd,CancellationToken token)
    {
        SoftwareBitmap? bitmap=null;
        try{
            var item=Item(hwnd);
            // WGC does not reliably permit a second session on a previously used pool.
            using var pool=Direct3D11CaptureFramePool.CreateFreeThreaded(Device(),DirectXPixelFormat.B8G8R8A8UIntNormalized,1,item.Size);
            using var session=pool.CreateCaptureSession(item);session.IsCursorCaptureEnabled=false;
            var arrival=new Core.CaptureFrameSignal();
            // The delegate captures only the managed signal, not the pool,
            // session, HWND, or UI. Close makes an already queued call inert.
            Windows.Foundation.TypedEventHandler<Direct3D11CaptureFramePool,object> arrived=(_,_)=>arrival.Notify();
            pool.FrameArrived+=arrived;
            try{
                token.ThrowIfCancellationRequested();session.StartCapture();
                long started=Environment.TickCount64;
                while(true){
                    token.ThrowIfCancellationRequested();
                    using(var frame=pool.TryGetNextFrame()){
                        if(frame!=null){
                            bitmap=await SoftwareBitmap.CreateCopyFromSurfaceAsync(frame.Surface,BitmapAlphaMode.Premultiplied);
                            token.ThrowIfCancellationRequested();
                            break;
                        }
                    }
                    long remaining=450-(Environment.TickCount64-started);
                    if(remaining<=0)break;
                    try{if(!await arrival.WaitAsync().WaitAsync(TimeSpan.FromMilliseconds(remaining),token))break;}
                    catch(TimeoutException){break;}
                }
            }finally{
                arrival.Close();
                try{pool.FrameArrived-=arrived;}catch{Win32.RecordGraphicsReleaseFailure();throw;}
            }
        }catch{bitmap?.Dispose();throw;}
        return bitmap;
    }
    internal static void Dispose(){var current=device;device=null;current?.Dispose();}
}