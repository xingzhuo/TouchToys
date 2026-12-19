using System;
using System.Collections.Generic;
using System.Linq;
using Microsoft.UI.Dispatching;

namespace TouchAssistant.Native;

// Event-driven: reassert topmost after foreground changes, without activating overlays.
internal static class OverlayOrder
{
    private static readonly Dictionary<nint,int> windows = new();
    private static KeyValuePair<nint,int>[]? orderedWindows;
    private static KeyValuePair<nint,int>[] OrderedWindows=>orderedWindows??=windows.OrderBy(x=>x.Value).ToArray();
    private static IDisposable? foregroundSubscription;
    private static nint lastForeground;

    [System.Runtime.InteropServices.DllImport("user32")] private static extern bool IsWindowVisible(nint window);
    private static IDisposable? orderSubscription;
    private static bool closing;
    internal static void BeginHostExit(){closing=true;orderSubscription?.Dispose();orderSubscription=null;}
    internal static bool ConfirmHostExit(){BeginHostExit();foregroundSubscription?.Dispose();foregroundSubscription=null;ForegroundChanged=null;return windows.Count==0;}
    public static event Action<nint>? ForegroundChanged;
    public static void Register(nint hwnd,int priority=0)
    {
        if(closing||hwnd==0)return;windows[hwnd]=priority;orderedWindows=null;
        foregroundSubscription ??= ForegroundEvents.Subscribe(Changed);
        orderSubscription??=WindowChangeEvents.Subscribe(WindowChangeEvents.Change.Order,()=>{if(!closing&&windows.Count!=0)RaiseAll();});
        Raise(hwnd);
    }
    public static void Remove(nint hwnd)
    {
        windows.Remove(hwnd);orderedWindows=null;DesktopVisibility.ForgetWindow(hwnd);
        if (windows.Count == 0) { foregroundSubscription?.Dispose(); foregroundSubscription=null; lastForeground=0; orderSubscription?.Dispose();orderSubscription=null; }
    }
    private static void Changed(nint next)
    {
        if(closing||next==lastForeground)return;
        lastForeground=next;ForegroundChanged?.Invoke(next);RaiseAll();
    }

    public static void RaiseAll(){if(closing)return;foreach(var pair in OrderedWindows)RaiseNative(pair.Key);}
    public static void Raise(nint hwnd){if(closing)return;RaiseNative(hwnd);if(windows.TryGetValue(hwnd,out int priority)&&priority<0)foreach(var pair in OrderedWindows)if(pair.Value>priority)RaiseNative(pair.Key);}
    private static void RaiseNative(nint hwnd) { if(closing||Win32.GetWindowThreadProcessId(hwnd,out uint pid)==0||pid!=Environment.ProcessId)return;if(!DesktopVisibility.CanShow(hwnd)){Win32.ShowWindow(hwnd,0);return;}if(IsWindowVisible(hwnd)) Win32.SetWindowPos(hwnd, -1, 0, 0, 0, 0, 0x13); }
}
