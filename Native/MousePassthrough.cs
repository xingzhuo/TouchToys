using System;
using System.Runtime.InteropServices;
using System.Collections.Generic;
using Microsoft.UI.Dispatching;

namespace TouchAssistant.Native;

// Temporarily removes a layered overlay from real mouse hit testing before Windows
// dispatches the original event. No synthetic click or cross-process message forwarding.
internal sealed class MousePassthrough : IDisposable
{
    [StructLayout(LayoutKind.Sequential)] private struct Mouse { public Win32.POINT Point; public uint Data, Flags, Time; public nuint Extra; }
    private readonly WindowPassthroughBit transparentBit;
    private readonly nint window;
    private readonly Func<bool> enabled;
    private readonly Func<bool>? suppressTouchMouse;private readonly bool suppressFirstTouch;
    private static Win32.POINT lastMouse;private static bool hasMouse,hasRealMouse;
    internal static long LastRealMouseAt;
    internal static event Action? RealMouseActivity;
    [DllImport("user32")]private static extern bool SetCursorPos(int x,int y);
    // Only restore a position that came from a real (non-touch) mouse event.
    // A remote-stream session may boot with the system cursor parked in the
    // middle of the desktop; restoring that stale point makes TT look like it
    // left a fixed pointer behind. Touch-only sessions must not call SetCursorPos.
    public static void RestoreMousePosition(){if(closing||!hasRealMouse||DesktopVisibility.Locked||!InputDesktopState.CanInteract())return;var target=lastMouse;if(!Win32.GetCursorPos(out var current)){releaseFault=true;return;}if(current.X==target.X&&current.Y==target.Y)return;if(DesktopVisibility.Locked||!InputDesktopState.CanInteract()||!SetCursorPos(target.X,target.Y)||!InputDesktopState.CanInteract()||!Win32.GetCursorPos(out var actual)||actual.X!=target.X||actual.Y!=target.Y)releaseFault=true;}
    public static Win32.POINT LastMousePosition {get{if(!hasMouse)Win32.GetCursorPos(out lastMouse);return lastMouse;}}
    private static readonly Win32.HookProc callback = OnMouse;
    private static readonly List<MousePassthrough> registrations = new();
    [DllImport("user32")] private static extern bool IsWindowVisible(nint window);
    private readonly OverlayTimer restore;
    private static nint hook;
    private static bool closing,releaseFault;
    private static void ReleaseHook(){if(hook!=0){if(Win32.UnhookWindowsHookEx(hook))hook=0;else releaseFault=true;}}
    internal static void BeginHostExit(){closing=true;}
    internal static bool ConfirmHostExit(){closing=true;foreach(var entry in registrations.ToArray())entry.Dispose();ReleaseHook();return !releaseFault&&hook==0&&registrations.Count==0;}
    private bool disposed;
    private readonly bool retainWhileMouseInside;
    public MousePassthrough(nint window, Func<bool> enabled,Func<bool>? suppressTouchMouse=null,bool suppressFirstTouch=false,bool retainWhileMouseInside=false)
    {
        this.retainWhileMouseInside=retainWhileMouseInside;this.suppressFirstTouch=suppressFirstTouch;this.window = window;transparentBit=new(window); this.enabled = enabled;this.suppressTouchMouse=suppressTouchMouse;if(!hasMouse){Win32.GetCursorPos(out lastMouse);hasMouse=true;}
        restore = new OverlayTimer(DispatcherQueue.GetForCurrentThread()); restore.IsRepeating = false; restore.Interval = TimeSpan.FromMilliseconds(30);
        restore.Tick += (_, _) => {
            if(closing||disposed)return;
            // A stationary mouse must not lose hover, sizing, or game edge scrolling.
            if(retainWhileMouseInside&&enabled()&&IsWindowVisible(window)&&Win32.GetCursorPos(out var point)&&Contains(point))return;
            Reset();
        };
        if(!closing){if(registrations.Count==0)DesktopVisibility.Changed+=DesktopChanged;registrations.Add(this);DesktopChanged();}
    }
    private static void DesktopChanged(){
        if(closing||DesktopVisibility.Locked){ReleaseHook();foreach(var entry in registrations){entry.restore.Stop();entry.Reset();}}
        else if(registrations.Count>0&&hook==0)hook=Win32.SetWindowsHookEx(14,callback,Win32.GetModuleHandle(null),0);
    }
    private static nint OnMouse(int code, nuint message, nint data)
    {
        if(closing||code<0)return Win32.CallNextHookEx(hook,code,message,data);
        var sample=Marshal.PtrToStructure<Mouse>(data);
        bool real=(sample.Extra&0xffffff00)!=0xff515700;
        if(real){lastMouse=sample.Point;hasMouse=hasRealMouse=true;LastRealMouseAt=Environment.TickCount64;try{RealMouseActivity?.Invoke();}catch{}bool relevant=false;
            foreach(var entry in registrations){bool hit=entry.enabled()&&IsWindowVisible(entry.window)&&entry.Contains(sample.Point);relevant|=hit;if(!hit&&entry.retainWhileMouseInside)entry.Reset();}
            // Outside a passthrough region there is nothing to intercept or suppress.
            if(!relevant)return Win32.CallNextHookEx(hook,code,message,data);
        }
        bool visible=false;foreach(var entry in registrations)if(IsWindowVisible(entry.window)){visible=true;break;}
        if(!visible||DesktopVisibility.Locked||!InputDesktopState.CanInteract())return Win32.CallNextHookEx(hook,code,message,data);
        if (code >= 0) {
            var mouse = Marshal.PtrToStructure<Mouse>(data);
            // Touch-promoted mouse messages must continue to reach the touch overlay.
            bool touch = (mouse.Extra & 0xffffff00) == 0xff515700;
            if(touch){foreach(var entry in registrations)if(entry.retainWhileMouseInside){entry.restore.Stop();entry.Reset();}foreach(var entry in registrations)if(IsWindowVisible(entry.window)&&(entry.suppressTouchMouse?.Invoke()==true||(entry.suppressFirstTouch&&entry.enabled()&&Win32.GetWindowRect(entry.window,out var rect)&&mouse.Point.X>=rect.Left&&mouse.Point.X<rect.Right&&mouse.Point.Y>=rect.Top&&mouse.Point.Y<rect.Bottom)))return 1;}
            else{lastMouse=mouse.Point;hasMouse=hasRealMouse=true;}
            if(!touch)foreach(var entry in registrations){
            if (entry.enabled() && IsWindowVisible(entry.window) && Win32.GetWindowRect(entry.window, out var box) && mouse.Point.X >= box.Left && mouse.Point.X < box.Right && mouse.Point.Y >= box.Top && mouse.Point.Y < box.Bottom) {
                if(!entry.transparentBit.Owned&&!entry.transparentBit.Apply())releaseFault=true;
                if(!entry.retainWhileMouseInside){entry.restore.Stop();entry.restore.Start();}
            }else if(entry.retainWhileMouseInside)entry.Reset();
            }
        }
        return Win32.CallNextHookEx(hook, code, message, data);
    }
    private bool Contains(Win32.POINT point)=>Win32.GetWindowRect(window,out var box)&&point.X>=box.Left&&point.X<box.Right&&point.Y>=box.Top&&point.Y<box.Bottom;
    private void Reset(){if(!transparentBit.Restore())releaseFault=true;}
    public void Dispose() { if(disposed)return;disposed=true;registrations.Remove(this); if(registrations.Count==0){DesktopVisibility.Changed-=DesktopChanged;ReleaseHook();} restore.Dispose(); Reset(); }
}
