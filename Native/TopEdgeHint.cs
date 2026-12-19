using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Microsoft.UI.Dispatching;
using TouchAssistant.Services;
namespace TouchAssistant.Native;

// Reuse the original visual, without creating edge-input surfaces or a
// permanent gesture service. Rasterize once; animate position only.
internal sealed class TopEdgeHint : IDisposable {
    private const string ClassName="TouchAssistant.TopEdgeVisualHint";
    private static readonly Win32.WndProc procedure=Procedure;
    private static bool registered;
    private readonly List<(nint Handle,int X,int Y,int Width,int Height,double Scale)> windows=new();
    private OverlayTimer? timer;
    private long started;
    private bool disposed;
    [DllImport("user32")]private static extern bool EnumDisplayMonitors(nint dc,nint clip,MonitorCallback callback,nint data);
    private delegate bool MonitorCallback(nint monitor,nint dc,ref Win32.RECT rect,nint data);
    [DllImport("user32")]private static extern bool IsWindow(nint window);
    private static nint Procedure(nint h,uint msg,nuint wp,nint lp)=>
        msg==0x84?-1:msg==0x21?3:Win32.DefWindowProc(h,msg,wp,lp);
    internal static int Offset(double elapsedSeconds,double scale)=>
        elapsedSeconds<=0||elapsedSeconds>=1?0:(int)(Math.Sin(elapsedSeconds*Math.PI)*3*scale);
    public void Show(){
        ObjectDisposedException.ThrowIf(disposed,this);Clear();
        if(DesktopVisibility.Locked||!InputDesktopState.CanInteract())return;
        if(!registered){
            var cls=new Win32.WNDCLASS{lpfnWndProc=procedure,hInstance=Win32.GetModuleHandle(null),lpszClassName=ClassName};
            if(Win32.RegisterClass(ref cls)==0)throw new InvalidOperationException("Top edge visual window class unavailable.");
            registered=true;
        }
        Exception? failure=null;
        try{
            bool enumerated=EnumDisplayMonitors(0,0,(nint monitor,nint dc,ref Win32.RECT rect,nint data)=>{
                try{
                    double scale=Win32.Scale(new(rect.Left,rect.Top));
                    int w=rect.Width/3,h=Math.Max(3,(int)(4*scale)),y=rect.Top+2;
                    if(w<=h)return true;
                    foreach(int x in new[]{rect.Left,rect.Right-w}){
                        var hwnd=Win32.CreateWindowEx(0x080800A8,ClassName,"TouchToys edge hint",0x80000000,x,y,w,h,0,0,Win32.GetModuleHandle(null),0);
                        if(hwnd==0)throw new InvalidOperationException("Top edge visual window unavailable.");
                        windows.Add((hwnd,x,y,w,h,scale));
                        GestureBarAppearance.Draw(hwnd,x,y,w,h,true,true);
                        Win32.ShowWindow(hwnd,4);
                    }
                    return true;
                }catch(Exception error){failure=error;return false;}
            },0);
            if(!enumerated||failure!=null)throw failure??new InvalidOperationException("Monitor enumeration failed.");
            if(windows.Count==0)return;
            timer??=CreateTimer();
            started=Environment.TickCount64;timer.Start();
        }catch{Clear();throw;}
    }
    private OverlayTimer CreateTimer(){
        var value=new OverlayTimer(DispatcherQueue.GetForCurrentThread());
        value.Interval=TimeSpan.FromMilliseconds(40);value.Tick+=Tick;return value;
    }
    private void Tick(OverlayTimer sender,object args){
        if(disposed||!ReferenceEquals(timer,sender))return;
        try{
            double elapsed=(Environment.TickCount64-started)/1000d;
            if(elapsed>=1||DesktopVisibility.Locked||!InputDesktopState.CanInteract()){Clear();return;}
            foreach(var w in windows)
                if(!Win32.SetWindowPos(w.Handle,0,w.X,w.Y+Offset(elapsed,w.Scale),0,0,0x15))
                    throw new InvalidOperationException("Top edge hint positioning failed.");
        }catch(Exception error){
            Diagnostics.Error(error,"TopEdgeHint.Animation");
            try{Clear();}catch(Exception release){Diagnostics.Error(release,"TopEdgeHint.Release");}
        }
    }
    private void Clear(){
        if(timer!=null){timer.Dispose();timer=null;}
        for(int i=windows.Count-1;i>=0;i--){
            var hwnd=windows[i].Handle;
            Win32.ShowWindow(hwnd,0);
            if(!IsWindow(hwnd)||Win32.DestroyWindow(hwnd)||!IsWindow(hwnd))windows.RemoveAt(i);
        }
        if(windows.Count!=0)throw new InvalidOperationException("Top edge hint window release not confirmed.");
    }
    public void Dispose(){
        if(disposed&&windows.Count==0)return;disposed=true;Clear();
    }
}