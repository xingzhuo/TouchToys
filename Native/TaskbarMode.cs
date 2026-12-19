using System;
using System.IO;
using System.Runtime.InteropServices;
using TouchAssistant.Models;

namespace TouchAssistant.Native;

internal sealed class TaskbarMode : IDisposable
{
    [StructLayout(LayoutKind.Sequential)] private struct AppBarData { public uint Size; public nint Window; public uint Callback, Edge; public Win32.RECT Rect; public nint Parameter; }
    [DllImport("shell32")] private static extern nuint SHAppBarMessage(uint message, ref AppBarData data);
    [DllImport("user32", CharSet = CharSet.Unicode)] private static extern nint FindWindow(string cls, string? title);
    private readonly SettingsStore store;
    private readonly string recovery = Path.Combine(SettingsStore.DirectoryPath, "taskbar-restore.txt");
    private uint? original;
    private bool active,disposed;
    private bool restorationFault;
    private readonly string revealRecovery=Path.Combine(SettingsStore.DirectoryPath,"taskbar-reveal-restore.txt");
    private readonly OverlayTimer revealTimer;
    public TaskbarMode(SettingsStore settings) { store = settings; Recover(); RestoreReveal();revealTimer=new OverlayTimer(Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread());revealTimer.Interval=TimeSpan.FromSeconds(4);revealTimer.IsRepeating=false;revealTimer.Tick+=(_,_)=>{if(!disposed)RestoreReveal();};store.Changed += Update; Update(); }
    public void Reveal()
    {
        if(disposed||DesktopVisibility.Locked||!InputDesktopState.CanInteract())return;
        try{
            // Preserve the existing temporary reveal on repeated gestures.
            if(File.Exists(revealRecovery)&&(!uint.TryParse(File.ReadAllText(revealRecovery),out var saved)||saved>3||FindWindow("Shell_TrayWnd",null)==0)){restorationFault=true;return;}
            uint state=State();
            if((state&1)!=0){if(File.Exists(revealRecovery)&&!RestoreJournal(revealRecovery,false)){restorationFault=true;return;}Directory.CreateDirectory(SettingsStore.DirectoryPath);File.WriteAllText(revealRecovery,state.ToString());Set(state&~1u);}
            // Showing the taskbar must never send Win/T or steal keyboard focus.
            var handle=FindWindow("Shell_TrayWnd",null);if(handle!=0)Win32.ShowWindow(handle,4);
            revealTimer.Stop();revealTimer.Start();
            Services.Diagnostics.Event("Taskbar","边缘手势显示任务栏");
        }catch(Exception error){Services.Diagnostics.Error(error,"Taskbar.Reveal");}
    }
    private void RestoreReveal()
    {
        if(!RestoreJournal(revealRecovery,false))restorationFault=true;
    }
    public static bool AutoHide { get { try { return (State() & 1) != 0; } catch { return false; } } }
    private static uint State() { var data = new AppBarData { Size = (uint)Marshal.SizeOf<AppBarData>() }; return (uint)SHAppBarMessage(4, ref data); }
    private static void Set(uint state) { var data = new AppBarData { Size = (uint)Marshal.SizeOf<AppBarData>(), Window = FindWindow("Shell_TrayWnd", null), Parameter = (nint)state }; if (data.Window != 0) SHAppBarMessage(10, ref data); }
    private static bool RestoreJournal(string path,bool hidden){
        try{
            if(!File.Exists(path))return true;
            if(!uint.TryParse(File.ReadAllText(path),out uint previous)||previous>3||FindWindow("Shell_TrayWnd",null)==0)return false;
            uint expected=hidden?previous|1u:previous&~1u;
            uint current=State();if(current>3)return false;
            if(!Core.OwnedStateRestore.TryRestore(previous,expected,current,Set,State))return false;
            // A different current state belongs to a later external change.
            File.Delete(path);return !File.Exists(path);
        }catch(Exception error){Services.Diagnostics.Error(error,"Taskbar.Restore");return false;}
    }
    internal static bool RecoverPendingExit(string directory){
        // Temporary reveal is nested inside the original auto-hide state.
        return RestoreJournal(Path.Combine(directory,"taskbar-reveal-restore.txt"),false)&&
            RestoreJournal(Path.Combine(directory,"taskbar-restore.txt"),true);
    }
    private void Recover(){if(!RestoreJournal(recovery,true))restorationFault=true;}
    private void Update() {
        if(disposed)return;
        bool requested = false;
        if (active == requested) return;
        active = requested;
        if (!active) { Restore(); return; }
        uint state = State(); if ((state & 1) != 0) return;
        try { Directory.CreateDirectory(SettingsStore.DirectoryPath); File.WriteAllText(recovery, state.ToString()); original = state; Set(state | 1); }
        catch (Exception error) { App.Log(error); }
    }
    private void Restore() {
        if((original!=null&&!File.Exists(recovery))||!RestoreJournal(recovery,true)){restorationFault=true;return;}original=null;
    }
    internal bool StopForHostExit(){if(!disposed){disposed=true;revealTimer.Dispose();store.Changed-=Update;RestoreReveal();Restore();}return !restorationFault&&original==null&&!File.Exists(recovery)&&!File.Exists(revealRecovery);}
    public void Dispose()=>StopForHostExit();
}
