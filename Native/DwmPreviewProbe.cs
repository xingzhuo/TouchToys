using System;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
namespace TouchAssistant.Native;

// Test-only capability probe, using two windows owned by this process.
internal static class DwmPreviewProbe
{
    [StructLayout(LayoutKind.Sequential)] private struct Properties {public uint Flags;public Win32.RECT Destination,Source;public byte Opacity;[MarshalAs(UnmanagedType.Bool)]public bool Visible;[MarshalAs(UnmanagedType.Bool)]public bool ClientOnly;}
    [DllImport("dwmapi")]private static extern int DwmRegisterThumbnail(nint destination,nint source,out nint thumbnail);
    [DllImport("dwmapi")]private static extern int DwmUpdateThumbnailProperties(nint thumbnail,ref Properties properties);
    [DllImport("dwmapi")]private static extern int DwmUnregisterThumbnail(nint thumbnail);
    [DllImport("dwmapi")]private static extern int DwmFlush();
    [DllImport("gdi32")]private static extern nint CreateSolidBrush(uint color);
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern bool UnregisterClass(string name,nint instance);
    [DllImport("user32")]private static extern bool IsIconic(nint window);
    [DllImport("user32")]private static extern nint WindowFromPoint(Win32.POINT point);
    private static nint SetStyle(nint h,int index,nint value) => TouchAssistant.Native.WindowLong.Set(h, index, value);
    [DllImport("user32")]private static extern bool SetLayeredWindowAttributes(nint h,uint key,byte alpha,uint flags);
    internal static async Task<string> CheckAsync()
    {
        Win32.WndProc callback=Win32.DefWindowProc;nint source=0,secondSource=0,destination=0,thumbnail=0;var instance=Win32.GetModuleHandle(null);string sourceClass="TouchAssistant.Probe.Source",destinationClass="TouchAssistant.Probe.Destination";
        var red=CreateSolidBrush(0x002D20CC);var gray=CreateSolidBrush(0x00404040);
        try{
            var cls=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=instance,hbrBackground=red,lpszClassName=sourceClass};Win32.RegisterClass(ref cls);cls.hbrBackground=gray;cls.lpszClassName=destinationClass;Win32.RegisterClass(ref cls);
            Win32.GetCursorPos(out var point);var work=Win32.Monitor(point).rcWork;
            source=Win32.CreateWindowEx(0x08000088,sourceClass,"Preview source test",0x80000000,work.Left+40,work.Top+60,220,160,0,0,instance,0);
            destination=Win32.CreateWindowEx(0x08000088,destinationClass,"Preview destination test",0x80000000,work.Left+300,work.Top+60,220,160,0,0,instance,0);secondSource=Win32.CreateWindowEx(0x08000088,destinationClass,"Preview retarget source",0x80000000,work.Left+40,work.Top+260,220,160,0,0,instance,0);
            Win32.ShowWindow(source,4);Win32.ShowWindow(destination,4);Win32.ShowWindow(secondSource,4);await Task.Delay(150);
            int registered=DwmRegisterThumbnail(destination,source,out thumbnail);if(registered!=0)return $"Register HRESULT=0x{registered:X8}";
            var properties=new Properties{Flags=1|4|8|16,Destination=new Win32.RECT{Left=0,Top=0,Right=220,Bottom=160},Opacity=255,Visible=true,ClientOnly=false};DwmUpdateThumbnailProperties(thumbnail,ref properties);DwmFlush();await Task.Delay(150);
            Color Sample(){Win32.GetWindowRect(destination,out var rect);using var bitmap=new Bitmap(1,1);using(var graphics=Graphics.FromImage(bitmap))graphics.CopyFromScreen(rect.Left+110,rect.Top+80,0,0,new Size(1,1));return bitmap.GetPixel(0,0);}
            var normal=Sample();Win32.ShowWindow(source,6);await Task.Delay(350);DwmFlush();var minimized=Sample();
            SetStyle(destination,-20,0x080800A8);SetLayeredWindowAttributes(destination,0,255,2);DwmFlush();await Task.Delay(150);var layered=Sample();
            DwmUnregisterThumbnail(thumbnail);thumbnail=0;SetStyle(destination,-20,0x08080088);
            using var live=DwmThumbnail.Create(source);Win32.GetWindowRect(destination,out var target);
            live?.Update(target.Left,target.Top,220,160,0,work,1,14);DwmFlush();await Task.Delay(150);var liveColor=Sample();bool passes=WindowFromPoint(new(target.Left+110,target.Top+80))==destination;
            if(live==null||!passes||!IsIconic(source)||minimized.R<=150||minimized.G>=80||liveColor.R<=150||liveColor.G>=80)
                throw new InvalidOperationException($"Minimized preview regression: source={minimized}, host={liveColor}, passThrough={passes}.");
            var png=live.Snapshot();using var stream=new System.IO.MemoryStream(png);using var snapshot=new Bitmap(stream);var retained=snapshot.GetPixel(snapshot.Width/2,snapshot.Height/2);
            if(retained.R<=150||retained.G>=80)throw new InvalidOperationException("最小化预览缓存不是源窗口画面。");
            var captureWatch=System.Diagnostics.Stopwatch.StartNew();
            live.PrepareOffscreen(220,160);var hidden=await WindowSnapshot.Capture(live.Handle,default)??throw new InvalidOperationException("离屏预览没有返回帧。");
            double firstCaptureMs=captureWatch.Elapsed.TotalMilliseconds;
            using var hiddenStream=new System.IO.MemoryStream(hidden);using var hiddenBitmap=new Bitmap(hiddenStream);var hiddenColor=hiddenBitmap.GetPixel(hiddenBitmap.Width/2,hiddenBitmap.Height/2);
            if(hiddenColor.R<=150||hiddenColor.G>=80)throw new InvalidOperationException($"离屏最小化预览颜色错误：{hiddenColor}。");
            nint stableHost=live.Handle;
            if(!live.Retarget(secondSource)||live.Handle!=stableHost)throw new InvalidOperationException("复用取图宿主时切换 DWM 来源失败或改变了 HWND。");
            live.PrepareOffscreen(220,160);DwmFlush();await Task.Delay(100);
            captureWatch.Restart();
            var retargeted=await WindowSnapshot.Capture(live.Handle,default)??throw new InvalidOperationException("复用取图宿主后没有返回第二个窗口的画面。");
            double secondCaptureMs=captureWatch.Elapsed.TotalMilliseconds;
            using var retargetStream=new System.IO.MemoryStream(retargeted);using var retargetBitmap=new Bitmap(retargetStream);
            var retargetColor=retargetBitmap.GetPixel(retargetBitmap.Width/2,retargetBitmap.Height/2);
            if(retargetColor.R<35||retargetColor.R>95||retargetColor.G<35||retargetColor.G>95||retargetColor.B<35||retargetColor.B>95)
                throw new InvalidOperationException($"复用 HWND 后没有切换到第二个窗口画面：{retargetColor}。");
            return $"Offscreen={hiddenColor.R},{hiddenColor.G},{hiddenColor.B}; LiveHost={liveColor.R},{liveColor.G},{liveColor.B}; PassThrough={passes}; Layered={layered.R},{layered.G},{layered.B}; Normal={normal.R},{normal.G},{normal.B}; Minimized={minimized.R},{minimized.G},{minimized.B}; Iconic={IsIconic(source)}; Retained={minimized.R>150&&minimized.G<80&&minimized.B<90}; Retarget=PASS; StableHost={stableHost==live.Handle}; FirstCaptureMs={firstCaptureMs:F1}; SecondCaptureMs={secondCaptureMs:F1}";
        }finally{if(thumbnail!=0)DwmUnregisterThumbnail(thumbnail);if(destination!=0)Win32.DestroyWindow(destination);if(secondSource!=0)Win32.DestroyWindow(secondSource);if(source!=0)Win32.DestroyWindow(source);UnregisterClass(sourceClass,instance);UnregisterClass(destinationClass,instance);Win32.DeleteObject(red);Win32.DeleteObject(gray);GC.KeepAlive(callback);}
    }
}
