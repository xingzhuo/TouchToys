using System;
using System.Runtime.InteropServices;

namespace TouchAssistant.Native;

internal static class Win32
{
    public delegate nint WndProc(nint hwnd, uint msg, nuint wp, nint lp);
    public delegate nint HookProc(int code, nuint wp, nint lp);
    public delegate void WinEventProc(nint hook, uint evt, nint hwnd, int objectId, int childId, uint thread, uint time);
    [DllImport("user32")] public static extern nint SetWinEventHook(uint min, uint max, nint module, WinEventProc callback, uint process, uint thread, uint flags);
    [DllImport("user32")] public static extern bool UnhookWinEvent(nint hook);
    [DllImport("user32")] public static extern nint GetAncestor(nint hwnd, uint flags);
    [DllImport("user32")] public static extern uint GetWindowThreadProcessId(nint hwnd, out uint process);
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; public POINT(int x, int y) { X = x; Y = y; } }
    [StructLayout(LayoutKind.Sequential)] public struct SIZE { public int X, Y; public SIZE(int x, int y) { X = x; Y = y; } }
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; public int Width => Right - Left; public int Height => Bottom - Top; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] public struct WNDCLASS { public uint style; public WndProc lpfnWndProc; public int cbClsExtra, cbWndExtra; public nint hInstance, hIcon, hCursor, hbrBackground; public string? lpszMenuName; public string lpszClassName; }
    [StructLayout(LayoutKind.Sequential)] public struct MONITORINFO { public int cbSize; public RECT rcMonitor, rcWork; public uint dwFlags; }
    [StructLayout(LayoutKind.Sequential, Pack = 1)] public struct BLENDFUNCTION { public byte BlendOp, BlendFlags, SourceConstantAlpha, AlphaFormat; }
    [StructLayout(LayoutKind.Sequential)] public struct POINTER_INFO { public uint pointerType, pointerId, frameId, pointerFlags; public nint sourceDevice, hwndTarget; public POINT ptPixelLocation, ptHimetricLocation, ptPixelLocationRaw, ptHimetricLocationRaw; public uint dwTime, historyCount; public int InputData; public uint dwKeyStates; public ulong PerformanceCount; public uint ButtonChangeType; }
    [StructLayout(LayoutKind.Sequential)] public struct INPUT { public uint type; public INPUTUNION data; }
    [StructLayout(LayoutKind.Explicit)] public struct INPUTUNION { [FieldOffset(0)] public KEYBDINPUT ki; [FieldOffset(0)] public MOUSEINPUT mi; }
    [StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT { public ushort wVk, wScan; public uint dwFlags, time; public nuint dwExtraInfo; }
    [StructLayout(LayoutKind.Sequential)] public struct MOUSEINPUT { public int dx, dy; public uint mouseData, dwFlags, time; public nuint dwExtraInfo; }
    [DllImport("user32", CharSet = CharSet.Unicode)] public static extern ushort RegisterClass(ref WNDCLASS wc);
    [DllImport("kernel32", CharSet = CharSet.Unicode)] public static extern nint GetModuleHandle(string? name);
    // Only application-owned HWNDs are tracked. No polling or extra handles;
    // successful destruction removes the entry, and failed release stays sticky.
    private static readonly System.Collections.Generic.HashSet<nint> ownedWindows=new();
    private static int windowReleaseFault,graphicsReleaseFault;
    internal static void RecordWindowReleaseFailure()=>System.Threading.Interlocked.Exchange(ref windowReleaseFault,1);
    internal static void RecordGraphicsReleaseFailure()=>System.Threading.Interlocked.Exchange(ref graphicsReleaseFault,1);
    internal static bool GraphicsReleaseConfirmed=>System.Threading.Volatile.Read(ref graphicsReleaseFault)==0;
    internal static bool TrackOwnedWindow(nint window){
        if(window==0){RecordWindowReleaseFailure();return false;}
        lock(ownedWindows)return ownedWindows.Add(window);
    }
    private static bool IsOwnedWindow(nint window)=>GetWindowThreadProcessId(window,out uint pid)!=0&&pid==(uint)Environment.ProcessId;
    internal static void RetireWindowIfGone(nint window){
        lock(ownedWindows){if(!IsOwnedWindow(window))ownedWindows.Remove(window);}
    }
    internal static bool ConfirmOwnedWindowsReleased(){
        lock(ownedWindows){ownedWindows.RemoveWhere(h=>!IsOwnedWindow(h));return ownedWindows.Count==0&&System.Threading.Volatile.Read(ref windowReleaseFault)==0;}
    }
    [DllImport("user32", EntryPoint="CreateWindowExW", CharSet = CharSet.Unicode, ExactSpelling=true)] private static extern nint NativeCreateWindowEx(uint ex, string cls, string title, uint style, int x, int y, int w, int h, nint parent, nint menu, nint instance, nint param);
    public static nint CreateWindowEx(uint ex,string cls,string title,uint style,int x,int y,int w,int h,nint parent,nint menu,nint instance,nint param){
        var window=NativeCreateWindowEx(ex,cls,title,style,x,y,w,h,parent,menu,instance,param);
        if(window!=0)TrackOwnedWindow(window);
        return window;
    }
    [DllImport("user32",EntryPoint="DefWindowProcW",ExactSpelling=true)] public static extern nint DefWindowProc(nint h, uint m, nuint w, nint l);
    [DllImport("user32",EntryPoint="DestroyWindow")] private static extern bool NativeDestroyWindow(nint h);
    public static bool DestroyWindow(nint h){
        ReleaseOwnedCapture(h);
        bool released=NativeDestroyWindow(h);
        if(released){lock(ownedWindows)ownedWindows.Remove(h);}
        else if(h!=0){RecordWindowReleaseFailure();RetireWindowIfGone(h);}
        return released;
    }
    [DllImport("user32")] public static extern bool IsWindowVisible(nint h);
    [DllImport("user32")] public static extern bool IsWindow(nint h);
    [DllImport("user32",EntryPoint="ShowWindow")] private static extern bool NativeShowWindow(nint h, int cmd);
    public static bool ShowWindow(nint h,int cmd){if(cmd!=0&&DesktopVisibility.Locked){GetWindowThreadProcessId(h,out var pid);if(pid==Environment.ProcessId&&!DesktopVisibility.CanShow(h))return NativeShowWindow(h,0);}return NativeShowWindow(h,cmd);}
    [DllImport("user32",EntryPoint="SetWindowPos")] private static extern bool NativeSetWindowPos(nint h,nint after,int x,int y,int w,int height,uint flags);
    public static bool SetWindowPos(nint h,nint after,int x,int y,int w,int height,uint flags){if((flags&0x40)!=0&&DesktopVisibility.Locked){GetWindowThreadProcessId(h,out var pid);if(pid==Environment.ProcessId&&!DesktopVisibility.CanShow(h)){NativeShowWindow(h,0);flags&=~0x40u;}}return NativeSetWindowPos(h,after,x,y,w,height,flags);}
    [DllImport("user32")] public static extern nint GetDC(nint h);
    [DllImport("user32",EntryPoint="ReleaseDC")] private static extern int NativeReleaseDC(nint h,nint dc);
    public static int ReleaseDC(nint h,nint dc){int result=NativeReleaseDC(h,dc);if(dc!=0&&result==0)RecordGraphicsReleaseFailure();return result;}
    [DllImport("gdi32")] public static extern nint CreateCompatibleDC(nint dc);
    [DllImport("gdi32")] public static extern nint SelectObject(nint dc, nint o);
    [DllImport("gdi32",EntryPoint="DeleteObject")] private static extern bool NativeDeleteObject(nint o);
    public static bool DeleteObject(nint o){bool result=NativeDeleteObject(o);if(o!=0&&!result)RecordGraphicsReleaseFailure();return result;}
    [DllImport("gdi32",EntryPoint="DeleteDC")] private static extern bool NativeDeleteDC(nint dc);
    public static bool DeleteDC(nint dc){bool result=NativeDeleteDC(dc);if(dc!=0&&!result)RecordGraphicsReleaseFailure();return result;}
    [DllImport("user32")] public static extern bool UpdateLayeredWindow(nint h, nint dc, ref POINT dst, ref SIZE size, nint src, ref POINT origin, uint key, ref BLENDFUNCTION blend, uint flags);
    [DllImport("user32",SetLastError=true)] public static extern bool GetPointerInfo(uint id, out POINTER_INFO info);
    [DllImport("user32")] public static extern bool GetCursorPos(out POINT p);
    [DllImport("user32",EntryPoint="SetCapture")] private static extern nint NativeSetCapture(nint h);
    [DllImport("user32",EntryPoint="ReleaseCapture")] private static extern bool NativeReleaseCapture();
    [DllImport("user32")] private static extern nint GetCapture();
    [DllImport("kernel32")] private static extern uint GetCurrentThreadId();
    private static readonly System.Collections.Concurrent.ConcurrentDictionary<nint,uint> capturedWindows=new();
    private static volatile bool captureClosing,captureFault;
    internal static void BeginCaptureExit()=>captureClosing=true;
    internal static bool TryCapture(nint h){
        if(captureClosing||DesktopVisibility.Locked||!InputDesktopState.CanInteract())return false;
        uint thread=GetWindowThreadProcessId(h,out var pid);
        if(h==0||thread!=GetCurrentThreadId()||pid!=(uint)Environment.ProcessId)return false;
        var current=GetCapture();if(current!=0&&current!=h)return false;
        if(current==h)return capturedWindows.ContainsKey(h);
        NativeSetCapture(h);
        if(GetCapture()!=h){captureFault=true;return false;}
        capturedWindows[h]=thread;return true;
    }
    internal static bool ReleaseOwnedCapture(nint h){
        if(!capturedWindows.TryGetValue(h,out var thread))return true;
        if(thread!=GetCurrentThreadId()){captureFault=true;return false;}
        if(GetCapture()!=h){capturedWindows.TryRemove(h,out _);return true;}
        if(GetWindowThreadProcessId(h,out var pid)!=thread||pid!=(uint)Environment.ProcessId){captureFault=true;return false;}
        bool released=NativeReleaseCapture();bool gone=GetCapture()!=h;
        if(gone)capturedWindows.TryRemove(h,out _);
        if(!released||!gone)captureFault=true;
        return released&&gone;
    }
    internal static bool ConfirmCaptureExit(){
        captureClosing=true;
        foreach(var h in new System.Collections.Generic.List<nint>(capturedWindows.Keys))ReleaseOwnedCapture(h);
        return !captureFault&&capturedWindows.Count==0;
    }
    [DllImport("user32", CharSet = CharSet.Unicode)] public static extern nint LoadCursor(nint instance, nint name);
    [DllImport("user32")] public static extern nint SetCursor(nint cursor);
    public static nint ArrowCursor => LoadCursor(0, (nint)32512);
    [DllImport("user32")] public static extern nuint GetMessageExtraInfo();
    [DllImport("user32")] public static extern uint GetDoubleClickTime();
    [DllImport("user32")] public static extern bool SetWindowFeedbackSetting(nint h, int feedback, uint flags, uint size, ref int value);
    [DllImport("user32", CharSet = CharSet.Unicode)] public static extern bool SetProp(nint h, string key, nint data);
    [DllImport("user32")] public static extern nint MonitorFromPoint(POINT p, uint flags);
    [DllImport("user32")] public static extern bool GetMonitorInfo(nint monitor, ref MONITORINFO info);
    [DllImport("shcore")] public static extern int GetDpiForMonitor(nint monitor, int type, out uint x, out uint y);
    [DllImport("user32")] public static extern uint GetDpiForWindow(nint h);
    [DllImport("user32")] public static extern bool GetWindowRect(nint h, out RECT r);
    [DllImport("user32")] public static extern nint SetWindowsHookEx(int id, HookProc proc, nint module, uint thread);
    [DllImport("user32")] public static extern bool UnhookWindowsHookEx(nint hook);
    [DllImport("user32")] public static extern nint CallNextHookEx(nint hook, int code, nuint wp, nint lp);
    [DllImport("user32")] public static extern uint SendInput(uint count, INPUT[] input, int size);
    [DllImport("user32",EntryPoint="SendInput")] public static extern uint SendInput(uint count, ref INPUT input, int size);
    public static readonly int InputSize=Marshal.SizeOf<INPUT>();
    [DllImport("user32")] public static extern bool LockWorkStation();
    [DllImport("user32")] public static extern nint GetForegroundWindow();
    [DllImport("user32")] public static extern bool SetForegroundWindow(nint h);
    [DllImport("user32")] public static extern short GetAsyncKeyState(int key);
    public static MONITORINFO Monitor(POINT p) { var m = new MONITORINFO { cbSize = Marshal.SizeOf<MONITORINFO>() }; GetMonitorInfo(MonitorFromPoint(p, 2), ref m); return m; }
    public static double Scale(POINT p) { GetDpiForMonitor(MonitorFromPoint(p, 2), 0, out uint dpi, out _); return dpi > 0 ? dpi / 96d : 1; }
    public static void SuppressFeedback(nint hwnd)
    {
        int disabled = 0;
        foreach (int f in new[] { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }) SetWindowFeedbackSetting(hwnd, f, 0, 4, ref disabled);
        SetProp(hwnd, "MicrosoftTabletPenServiceProperty", (nint)0x00110019);
    }
}
