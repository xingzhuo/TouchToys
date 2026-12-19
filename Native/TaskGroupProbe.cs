using System;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using TouchAssistant.Services;

namespace TouchAssistant.Native;

// Only uses owned test HWNDs; never moves, minimizes or closes a user's window.
internal static class TaskGroupProbe
{
    [DllImport("user32",CharSet=CharSet.Unicode)] private static extern bool UnregisterClass(string name,nint instance);
    internal static async Task CheckAsync()
    {
        Win32.WndProc callback=Win32.DefWindowProc;var instance=Win32.GetModuleHandle(null);
        const string name="TouchAssistant.GroupRestoreProbe";nint first=0,second=0;
        var cls=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=instance,lpszClassName=name};Win32.RegisterClass(ref cls);
        try{
            Win32.GetCursorPos(out var p);var work=Win32.Monitor(p).rcWork;
            first=Win32.CreateWindowEx(0x08000088,name,"Group test A",0x80000000,work.Left+40,work.Top+80,220,160,0,0,instance,0);
            second=Win32.CreateWindowEx(0x08000088,name,"Group test B",0x80000000,work.Left+260,work.Top+80,220,160,0,0,instance,0);
            if(first==0||second==0)throw new InvalidOperationException("Cannot create group test windows.");
            Win32.ShowWindow(first,4);Win32.ShowWindow(second,4);
            var targets=WindowCatalog.TargetsForWindow(first);
            if(!WindowCatalog.MatchesTarget(Environment.ProcessPath!,targets)||WindowCatalog.MatchesTarget("Z:\\missing-app.exe",targets))throw new InvalidOperationException("Window EXE identity matching failed.");
            Win32.GetWindowRect(first,out var a);Win32.GetWindowRect(second,out var b);
            var task=new RunningWindow(first,"Group test","",new(){new(new(first,"A",""),a,a),new(new(second,"B",""),b,b)});
            Win32.ShowWindow(first,6);Win32.SetWindowPos(second,0,b.Left+40,b.Top+40,120,100,0x14);
            WindowCatalog.ActivateTask(task,false);await Task.Delay(100);
            void AssertBounds(nint window,Win32.RECT expected){Win32.GetWindowRect(window,out var actual);if(WindowCatalog.Minimized(window)||actual.Left!=expected.Left||actual.Top!=expected.Top||actual.Width!=expected.Width||actual.Height!=expected.Height)throw new InvalidOperationException("Grouped task did not restore saved outer bounds.");}
            AssertBounds(first,a);AssertBounds(second,b);
            Win32.DestroyWindow(first);first=0;Win32.ShowWindow(second,6);
            WindowCatalog.ActivateTask(task,false);await Task.Delay(100);AssertBounds(second,b);
        }finally{if(first!=0)Win32.DestroyWindow(first);if(second!=0)Win32.DestroyWindow(second);UnregisterClass(name,instance);GC.KeepAlive(callback);}
    }
}
