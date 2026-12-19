using System;
using System.Diagnostics;
using System.IO;
using System.Threading.Tasks;
using TouchAssistant.Models;
namespace TouchAssistant.Native;

// Explicit --smoke-test --relay-integration-test only. A second process injects
// into our own blank window, proving the cross-process redirect/forward route.
internal static class RelayIntegrationTest
{
    internal static async Task<string> Run(SettingsStore store,GlobalTouchGestures relay)
    {
        int downs=0,ups=0,updates=0;
        var trace=new System.Collections.Concurrent.ConcurrentQueue<string>();relay.RelayDiagnostic=trace.Enqueue;
        Win32.WndProc callback=(h,m,w,l)=>{
            if(m==0x246)downs++;else if(m==0x247)ups++;else if(m==0x245)updates++;
            if(m is 0x246 or 0x245 or 0x247)return 0;
            if(m==0x21)return 3;
            return Win32.DefWindowProc(h,m,w,l);
        };
        var cls=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),hCursor=Win32.ArrowCursor,lpszClassName="TouchAssistant.RelayTest",hbrBackground=(nint)6};
        Win32.RegisterClass(ref cls);var area=Win32.Monitor(default).rcWork;int x=area.Left+area.Width/2-220,y=area.Top+area.Height/2-140;
        var window=Win32.CreateWindowEx(0x08000088,cls.lpszClassName,"Touch relay test",0x80000000,x,y,500,360,0,0,cls.hInstance,0);
        Process? child=null;
        try{
            Win32.ShowWindow(window,4);store.Value.MultiTouch.Enabled=true;store.Save();
            for(int i=0;i<30&&!relay.IsActive&&store.Value.MultiTouch.Enabled;i++)await Task.Delay(100);
            if(!relay.IsActive)throw new InvalidOperationException(relay.Status);
            var start=new ProcessStartInfo(Environment.ProcessPath!){UseShellExecute=false,CreateNoWindow=true};
            start.ArgumentList.Add("--inject-relay-fixture");start.ArgumentList.Add((x+100).ToString());start.ArgumentList.Add((y+100).ToString());
            child=Process.Start(start)??throw new InvalidOperationException("无法启动触摸注入子进程。");
            await child.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(20));await Task.Delay(300);
            if(child.ExitCode!=0||!relay.IsActive||downs!=9||ups!=9||updates<20)throw new InvalidOperationException($"Relay integration: child={child.ExitCode}, down={downs}, up={ups}, update={updates}; {relay.Status}");
            return $"PASS: external-process 2/3/4-finger slide/hold; down={downs}, up={ups}, updates={updates}; forwarding remained active.";
        }finally{
            relay.RelayDiagnostic=null;File.WriteAllLines(Path.Combine(AppContext.BaseDirectory,"relay-trace.txt"),trace);
            if(child!=null){if(!child.HasExited)child.Kill();child.Dispose();}
            store.Value.MultiTouch.Enabled=false;store.Save();await Task.Delay(100);Win32.DestroyWindow(window);GC.KeepAlive(callback);
        }
    }
}
