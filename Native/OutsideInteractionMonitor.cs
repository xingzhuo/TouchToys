using System;
using System.Runtime.InteropServices;
using System.Threading;

namespace TouchAssistant.Native;

// Never run WinUI, device queries, or user callbacks inside a low-level hook.
internal sealed class OutsideInteractionMonitor : IDisposable
{
    [StructLayout(LayoutKind.Sequential)] private struct MSG { public nint hwnd; public uint message; public nuint wp; public nint lp; public uint time; public Win32.POINT pt; public uint extra; }
    [DllImport("user32")] private static extern int GetMessage(out MSG message, nint hwnd, uint min, uint max);
    [DllImport("user32")] private static extern bool PeekMessage(out MSG message, nint hwnd, uint min, uint max, uint remove);
    [DllImport("user32")] private static extern bool PostThreadMessage(uint thread, uint message, nuint wp, nint lp);
    [DllImport("user32")] private static extern bool TranslateMessage(ref MSG message);
    [DllImport("user32")] private static extern nint DispatchMessage(ref MSG message);
    [DllImport("kernel32")] private static extern uint GetCurrentThreadId();
    private readonly nint panel;private readonly bool menuMonitor;
    private Action<bool>? outside;
    private readonly Thread thread;
    private readonly Win32.HookProc mouse;
    private readonly Win32.WinEventProc foreground;
    private volatile bool stopped, suspended;
    private volatile uint threadId;
    private static readonly object inventoryGate=new();
    private static readonly System.Collections.Generic.HashSet<OutsideInteractionMonitor> inventory=new();
    private static bool closing,releaseFault;
    private bool clean;
#if DEBUG
    internal static int DebugRetiredCallbacks{get{lock(inventoryGate){int count=0;foreach(var item in inventory)if(!item.thread.IsAlive&&item.outside!=null)count++;return count;}}}
#endif
    internal static void BeginHostExit(){lock(inventoryGate){closing=true;foreach(var item in inventory)item.RequestStop();}}
    internal static bool ConfirmHostExit(){BeginHostExit();OutsideInteractionMonitor[] remaining;lock(inventoryGate){remaining=new OutsideInteractionMonitor[inventory.Count];inventory.CopyTo(remaining);}var watch=System.Diagnostics.Stopwatch.StartNew();foreach(var item in remaining){int left=Math.Max(0,1500-(int)watch.ElapsedMilliseconds);if(!item.thread.Join(left))return false;}lock(inventoryGate){inventory.RemoveWhere(item=>item.clean&&!item.thread.IsAlive);return !releaseFault&&inventory.Count==0;}}
    private nint mouseHook, foregroundHook;
    private OutsideTouchShield? shield;
    public bool Suspended { set { suspended = value; shield?.SetSuspended(value); } }
    public void RefreshBounds() => shield?.Refresh();
    public OutsideInteractionMonitor(nint panel, Action<bool> outside,bool menuMonitor=false)
    {
        this.menuMonitor=menuMonitor;this.panel = panel; this.outside = outside;
        mouse = Mouse; foreground = Foreground;
        thread = new Thread(Run) { IsBackground = true, Name = "TouchAssistant.OutsideInput" };
        lock(inventoryGate){if(closing){stopped=true;return;}inventory.RemoveWhere(item=>item.clean&&!item.thread.IsAlive);inventory.Add(this);try{thread.Start();}catch{inventory.Remove(this);releaseFault=true;throw;}}
    }
    private void Run()
    {
        try{
        PeekMessage(out _,0,0,0,0);threadId=GetCurrentThreadId();if(stopped){clean=true;return;}
        mouseHook = Win32.SetWindowsHookEx(14, mouse, Win32.GetModuleHandle(null), 0);
        foregroundHook = Win32.SetWinEventHook(3, 3, 0, foreground, 0, 0, 0);
        if(!menuMonitor){shield = new OutsideTouchShield(panel, () => { if (!stopped && !suspended) outside?.Invoke(false); }); shield.SetSuspended(suspended);}
        int result=0;while(!stopped&&(result=GetMessage(out var message,0,0,0))>0){if(stopped)break;TranslateMessage(ref message);DispatchMessage(ref message);}clean=result>=0; }
        catch(Exception error){TouchAssistant.Services.Diagnostics.Error(error,"OutsideInteractionMonitor");}
        finally {
            try{if(shield is {} old){if(old.StopForHostExit())shield=null;else clean=false;}}
            catch(Exception error){clean=false;TouchAssistant.Services.Diagnostics.Error(error,"OutsideInteractionMonitor.Shield");}
            if(mouseHook!=0){if(Win32.UnhookWindowsHookEx(mouseHook))mouseHook=0;else clean=false;}
            if(foregroundHook!=0){if(Win32.UnhookWinEvent(foregroundHook))foregroundHook=0;else clean=false;}
            threadId=0;
            lock(inventoryGate){
                if(!clean)releaseFault=true;
                // Keep the monitor in the exit inventory until thread retirement is
                // verified, but no finished hook can call its panel owner again.
                outside=null;
            }
        }
    }
    private nint Mouse(int code, nuint wp, nint lp)
    {
        if (code >= 0 && !stopped && !suspended && (wp is 0x201 or 0x204 or 0x207 or 0x20B))
        {
            var point = Marshal.PtrToStructure<Win32.POINT>(lp);
            if ((menuMonitor?!OwnPopupAt(point):!SystemStatusBadge.ContainsInteraction(point))&&Win32.GetWindowRect(panel, out var r) && (point.X < r.Left || point.X >= r.Right || point.Y < r.Top || point.Y >= r.Bottom)) outside?.Invoke(false);
        }
        return Win32.CallNextHookEx(mouseHook, code, wp, lp);
    }
    [DllImport("user32")]private static extern nint WindowFromPoint(Win32.POINT point);
    private bool OwnPopupAt(Win32.POINT point){var h=WindowFromPoint(point);Win32.GetWindowThreadProcessId(h,out uint pid);if(pid!=Environment.ProcessId||h==panel)return false;var name=new System.Text.StringBuilder(128);GetClassName(h,name,128);return name.ToString().Contains("Popup",StringComparison.OrdinalIgnoreCase);}
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern int GetClassName(nint h,System.Text.StringBuilder name,int count);
    private void Foreground(nint hook, uint evt, nint hwnd, int obj, int child, uint tid, uint time)
    {
        if (stopped || suspended || hwnd == 0 || hwnd == panel || Win32.GetAncestor(hwnd, 3) == panel) return;
        Win32.GetWindowThreadProcessId(hwnd, out uint pid);
        // WinUI menu popup windows in this process are part of the panel interaction.
        if (pid != Environment.ProcessId) outside?.Invoke(true);
    }
    private void RequestStop(){stopped=true;uint target=threadId;if(target!=0)PostThreadMessage(target,0x12,0,0);}
    public void Dispose()=>RequestStop();
}
