using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;

namespace TouchAssistant.Services;

internal static class LauncherIcons
{
    [StructLayout(LayoutKind.Sequential)] private struct Size { public int Width, Height; }
    [ComImport, Guid("BCC18B79-BA16-442F-80C4-8A59C30C463B"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IShellItemImageFactory { [PreserveSig] int GetImage(Size size, uint flags, out nint bitmap); }
    [DllImport("shell32", CharSet = CharSet.Unicode, PreserveSig = true)] private static extern int SHCreateItemFromParsingName(string name, nint context, ref Guid iid, [MarshalAs(UnmanagedType.Interface)] out IShellItemImageFactory factory);
    [DllImport("gdi32")] private static extern bool DeleteObject(nint value);
    [StructLayout(LayoutKind.Sequential)] private struct NativeBitmap { public int Type, Width, Height, WidthBytes; public ushort Planes, BitsPixel; public nint Bits; }
    [DllImport("gdi32", EntryPoint = "GetObjectW")] private static extern int GetObject(nint value, int size, out NativeBitmap bitmap);
    [StructLayout(LayoutKind.Sequential)] private struct BitmapInfo { public uint Size; public int Width, Height; public ushort Planes, BitCount; public uint Compression, ImageSize; public int XPels, YPels; public uint Colors, Important; }
    [DllImport("gdi32")] private static extern int GetDIBits(nint dc, nint bitmap, uint start, uint lines, nint bits, ref BitmapInfo info, uint usage);
    private static readonly Core.AsyncWorkLifetime hostWork=new();
    private static int releaseFault;
    internal static void BeginHostExit()=>hostWork.Close();
    internal static async Task<bool> ConfirmHostExitAsync(){
        try{
            await hostWork.Close().WaitAsync(TimeSpan.FromSeconds(3));
            cache.Clear();windowCache.Clear();
            return System.Threading.Volatile.Read(ref releaseFault)==0;
        }catch(TimeoutException){return false;}
    }
    private static void ReleaseFault()=>System.Threading.Interlocked.Exchange(ref releaseFault,1);
    private static void ReleaseCom(object? value){
        if(value==null)return;
        try{Marshal.ReleaseComObject(value);}catch(Exception error){ReleaseFault();try{Diagnostics.Error(error,"LauncherIcons.Release");}catch{}}
    }
    private static readonly Dictionary<string, Task<ImageSource?>> cache = new(StringComparer.OrdinalIgnoreCase);
    [DllImport("user32", CharSet = CharSet.Unicode)] private static extern nint SendMessageTimeout(nint h, uint m, nuint w, nint l, uint flags, uint timeout, out nint result);
    private static nint GetClassIcon(nint h, int index) => TouchAssistant.Native.WindowLong.Class(h, index);
    [StructLayout(LayoutKind.Sequential)]private struct PropertyKey{public Guid Format;public uint Id;}
    [StructLayout(LayoutKind.Explicit,Size=24)]private struct PropertyValue{[FieldOffset(0)]public ushort Type;[FieldOffset(8)]public nint Text;}
    [ComImport,Guid("886D8EEB-8CF2-4446-8D02-CDBA1DBDCF99"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IPropertyStore{void GetCount(out uint count);void GetAt(uint index,out PropertyKey key);void GetValue(ref PropertyKey key,out PropertyValue value);}
    [DllImport("shell32")]private static extern int SHGetPropertyStoreForWindow(nint window,ref Guid iid,[MarshalAs(UnmanagedType.Interface)]out IPropertyStore store);
    [DllImport("ole32")]private static extern int PropVariantClear(ref PropertyValue value);
    private static string? WindowAppId(nint window)
    {
        IPropertyStore? store=null;PropertyValue value=default;
        try{var iid=typeof(IPropertyStore).GUID;if(SHGetPropertyStoreForWindow(window,ref iid,out store)!=0)return null;
            var key=new PropertyKey{Format=new("9F4C2855-9F79-4B39-A8D0-E1D42DE1D5F3"),Id=5};store.GetValue(ref key,out value);
            return value.Type==31?Marshal.PtrToStringUni(value.Text):null;
        }catch{return null;}finally{try{if(PropVariantClear(ref value)!=0)ReleaseFault();}finally{ReleaseCom(store);}}
    }
    private static readonly Dictionary<(nint,uint),Task<ImageSource?>> windowCache=new();
    public static async Task<ImageSource?> LoadWindowAsync(RunningWindow window)
    {
        using var activity=hostWork.Enter();if(activity==null)return null;
        Native.Win32.GetWindowThreadProcessId(window.Handle,out uint pid);var key=(window.Handle,pid);
        if(!windowCache.TryGetValue(key,out var work)){
            if(windowCache.Count>=96){foreach(var entry in new List<(nint,uint)>(windowCache.Keys))if(!WindowCatalog.IsWindow(entry.Item1))windowCache.Remove(entry);if(windowCache.Count>=96)windowCache.Clear();}
            windowCache[key]=work=LoadWindowCore(window);
        }
        var image=await work;if(image==null)windowCache.Remove(key);return hostWork.Closed?null:image;
    }
    private static async Task<ImageSource?> LoadWindowCore(RunningWindow window)
    {
        var appId=await Task.Run(()=>WindowAppId(window.Handle));
        if(hostWork.Closed)return null;
        if(appId?.Contains('!')==true){var actual=await LoadAsync(appId);if(actual!=null)return actual;}
        var packaged = window.Target.Contains('!') ? await LoadAsync(window.Target) : null;
        if (packaged != null) return packaged;
        // Minimized windows commonly answer WM_GETICON with the stock class icon.
        // Prefer their actual application resource, or the last successful HWND cache.
        if(WindowCatalog.Minimized(window.Handle)){
            var actual=await LoadAsync(window.Target);if(actual!=null)return actual;
            foreach(var target in WindowCatalog.TargetsForWindow(window.Handle)){actual=await LoadAsync(target);if(actual!=null)return actual;}
        }
        if(hostWork.Closed)return null;
        byte[]? bytes = await Task.Run(() =>
        {
            try
            {
                nint icon = 0;
                foreach (nuint type in new nuint[] { 1, 0, 2 }) { SendMessageTimeout(window.Handle, 0x7f, type, 0, 2, 100, out icon); if (icon != 0) break; }
                if (icon == 0) icon = GetClassIcon(window.Handle, -14);
                if (icon == 0) icon = GetClassIcon(window.Handle, -34);
                if (icon == 0) return null;
                using var owned = (Icon)Icon.FromHandle(icon).Clone(); using var bitmap = owned.ToBitmap(); using var output = new MemoryStream(); bitmap.Save(output, ImageFormat.Png); return output.ToArray();
            } catch { return null; }
        });
        if(hostWork.Closed)return null;
        if (bytes != null) { using var memory = new MemoryStream(bytes); using var stream = memory.AsRandomAccessStream(); var image = new BitmapImage(); await image.SetSourceAsync(stream); return image; }
        var result = await LoadAsync(window.Target);
        if (result != null) return result;
        string name = Path.GetFileName(window.Target).ToLowerInvariant();
        string fallback = name switch { "explorer.exe" => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe"), "systemsettings.exe" => "windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel", "calculatorapp.exe" or "calculator.exe" => "Microsoft.WindowsCalculator_8wekyb3d8bbwe!App", _ => "" };
        return fallback.Length == 0 ? null : await LoadAsync(fallback);
    }
    public static Task<ImageSource?> LoadAsync(string target)
    {
        if(hostWork.Closed)return Task.FromResult<ImageSource?>(null);
        if (cache.Count >= 160 && !cache.ContainsKey(target)) cache.Clear();
        if (!cache.TryGetValue(target, out var task)) cache[target] = task = LoadCore(target);
        return task;
    }
    private static async Task<ImageSource?> LoadCore(string target)
    {
        using var activity=hostWork.Enter();if(activity==null)return null;
        try
        {
            byte[]? bytes = await Task.Run(() => Extract(target));
            if (bytes == null||hostWork.Closed) return null;
            using var memory = new MemoryStream(bytes);
            using var stream = memory.AsRandomAccessStream();
            var image = new BitmapImage(); await image.SetSourceAsync(stream); return image;
        }
        catch { return null; }
    }
    private static byte[]? Extract(string target)
    {
        IShellItemImageFactory? factory = null; nint bitmap = 0;
        try
        {
            target=InternetShortcutIcons.Resolve(target);
            if(File.Exists(target)&&Path.GetExtension(target).Equals(".ico",StringComparison.OrdinalIgnoreCase)){
                using var icon=new Icon(target,new System.Drawing.Size(64,64));
                using var decoded=icon.ToBitmap();using var encoded=new MemoryStream();
                decoded.Save(encoded,ImageFormat.Png);return encoded.ToArray();
            }
            if (target.Contains('!') && !target.StartsWith("shell:", StringComparison.OrdinalIgnoreCase) && !File.Exists(target)) target = "shell:AppsFolder\\" + target;
            var iid = typeof(IShellItemImageFactory).GUID;
            Marshal.ThrowExceptionForHR(SHCreateItemFromParsingName(target, 0, ref iid, out factory));
            Marshal.ThrowExceptionForHR(factory.GetImage(new Size { Width = 64, Height = 64 }, 0x100, out bitmap)); // SIIGBF_ICONONLY, handles EXE and AppsFolder.
            GetObject(bitmap, Marshal.SizeOf<NativeBitmap>(), out var native);
            // Request a top-down DIB explicitly. Shell HBITMAP storage may be bottom-up.
            using var image = new Bitmap(native.Width, Math.Abs(native.Height), PixelFormat.Format32bppArgb);
            var data = image.LockBits(new Rectangle(0, 0, image.Width, image.Height), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
            nint dc = Native.Win32.GetDC(0);
            try
            {
                var info = new BitmapInfo { Size = 40, Width = image.Width, Height = -image.Height, Planes = 1, BitCount = 32 };
                if (GetDIBits(dc, bitmap, 0, (uint)image.Height, data.Scan0, ref info, 0) == 0) return null;
            }
            finally { try{if(dc!=0&&Native.Win32.ReleaseDC(0,dc)==0)ReleaseFault();}finally{image.UnlockBits(data);} }
            using var stream = new MemoryStream(); image.Save(stream, ImageFormat.Png); return stream.ToArray();
        }
        catch { return null; }
        finally { try{if(bitmap!=0&&!DeleteObject(bitmap))ReleaseFault();}finally{ReleaseCom(factory);} }
    }
}
