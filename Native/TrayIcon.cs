using System;
using System.Drawing;
using TouchAssistant.Services;
using System.Runtime.InteropServices;

namespace TouchAssistant.Native;

internal sealed class TrayIcon : IDisposable
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] private struct IconData
    {
        public uint Size; public nint Window; public uint Id, Flags, Callback; public nint Icon;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Tip;
        public uint State, StateMask;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string Info;
        public uint Version;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string Title;
        public uint InfoFlags; public Guid Guid; public nint BalloonIcon;
    }
    [DllImport("shell32", CharSet = CharSet.Unicode)] private static extern bool Shell_NotifyIcon(uint command, ref IconData data);
    [DllImport("user32", CharSet = CharSet.Unicode)] private static extern uint RegisterWindowMessage(string name);
    [DllImport("user32")] private static extern bool DestroyIcon(nint icon);
    [DllImport("user32")] private static extern nint CopyIcon(nint icon);
    [DllImport("user32")] private static extern uint GetDpiForSystem();
    [DllImport("user32")] private static extern int GetSystemMetricsForDpi(int index,uint dpi);
    private readonly Win32.WndProc procedure;
    private readonly uint taskbarCreated;
    private IconData data;
    private bool added,disposed;private string? pendingNotification;
    public event Action? Invoked;
    public event Action? ContextRequested;public event Action? PostureChanged;public event Func<bool>? ManualStandbyRequested;
    public TrayIcon()
    {
        procedure = WindowProc; taskbarCreated = RegisterWindowMessage("TaskbarCreated");
        var cls = new Win32.WNDCLASS { lpfnWndProc = procedure, hCursor = Win32.ArrowCursor, hInstance = Win32.GetModuleHandle(null), lpszClassName = "TouchAssistant.Tray" }; Win32.RegisterClass(ref cls);
        var window = Win32.CreateWindowEx(0, cls.lpszClassName, "TouchToys Tray", 0, 0, 0, 0, 0, 0, 0, cls.hInstance, 0);
        data = new IconData { Size = (uint)Marshal.SizeOf<IconData>(), Window = window, Id = 1, Flags = 0x87, Callback = 0x8001, Icon = LoadTrayIcon(), Tip = Localization.T("TouchToys · 触控辅助"), Info = "", Title = "", Version = 4 };
        Add();Localization.Changed+=RefreshLanguage;
    }
    private void RefreshLanguage(){data.Tip=Localization.T("TouchToys · 触控辅助");Shell_NotifyIcon(1,ref data);}
    private static nint LoadTrayIcon(){
        int size=Math.Max(16,GetSystemMetricsForDpi(49,GetDpiForSystem()));
        using var icon=new Icon(System.IO.Path.Combine(AppContext.BaseDirectory,"Assets","TouchToys.ico"),size,size);
        return CopyIcon(icon.Handle);
    }    private void Add() {
        added=Shell_NotifyIcon(0,ref data);
        if(!added)return;
        data.Version=4;Shell_NotifyIcon(4,ref data);
        if(!string.IsNullOrEmpty(pendingNotification)){var message=pendingNotification;pendingNotification=null;Notify(message);}
    }
    private void RefreshIcon(){var next=LoadTrayIcon();if(next==0)return;var old=data.Icon;data.Icon=next;Shell_NotifyIcon(1,ref data);if(old!=0&&!DestroyIcon(old))Win32.RecordGraphicsReleaseFailure();}
    private nint WindowProc(nint h, uint m, nuint wp, nint lp)
    {
        if(disposed)return Win32.DefWindowProc(h,m,wp,lp);
        if(m==0x004A&&ManualStandbyRequested!=null){
            if(!OriginalHostLifecycle.AcceptManualCoreRequest(unchecked((nint)wp),lp))return 0;
            return ManualStandbyRequested.Invoke()?6:0; // accepted intent, not clean exit
        }
        if (m == taskbarCreated && data.Window != 0) { added=false;RefreshIcon();Add(); }
        if(m==0x001A||m==0x0219||(m==0x0218&&wp is 7 or 18))PostureChanged?.Invoke();

        if (m is 0x001A or 0x02E0) RefreshIcon(); // display scaling / settings changed
        if (m == 0x8001)
        {
            uint action = (uint)(long)lp & 0xffff;
            if (action is 0x400 or 0x401) Invoked?.Invoke();
            else if (action == 0x7B) ContextRequested?.Invoke();
            return 0;
        }
        return Win32.DefWindowProc(h, m, wp, lp);
    }
    public void ClearPendingNotification()=>pendingNotification=null;
    public void Notify(string message)
    {
        if(disposed||string.IsNullOrWhiteSpace(message))return;
        if(!added){pendingNotification=message;return;}
        data.Flags=0x10;data.Info=message.Length>255?message[..255]:message;data.Title="TouchToys";data.InfoFlags=1;
        bool sent=Shell_NotifyIcon(1,ref data);data.Flags=0x87;
        if(!sent)pendingNotification=message;else pendingNotification=null;
    }
    public void Dispose() { if(disposed)return;disposed=true;Localization.Changed-=RefreshLanguage; if(added&&!Shell_NotifyIcon(2, ref data))Win32.RecordWindowReleaseFailure(); if(data.Icon!=0&&!DestroyIcon(data.Icon))Win32.RecordGraphicsReleaseFailure(); data.Icon=0;Win32.DestroyWindow(data.Window); data.Window = 0; Invoked=null;ContextRequested=null;PostureChanged=null;ManualStandbyRequested=null; }
}
