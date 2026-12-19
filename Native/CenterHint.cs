using System;
using TouchAssistant.Models;
using TouchAssistant.Services;
namespace TouchAssistant.Native;
// Every app hint shares the same passive, theme-aware acrylic surface.
internal sealed class CenterHint:IDisposable
{
    private UI.RectangleHintWindow? window;
    private string? passiveKey;
    private OverlayTimer? release;
    private bool disposed;
    internal bool HasWindow=>window is {IsDisposed:false};
    internal bool IsVisible=>window is {IsDisposed:false} hint&&Win32.IsWindowVisible(UI.Ui.Handle(hint));
    public void Show(GestureAction action,Win32.POINT origin,double seconds=0,bool custom=true,bool rectangle=false)
    {
        if(disposed)return;
        if(DesktopVisibility.Locked){Hide();return;}
        release?.Stop();if(window is {IsDisposed:true}){window=null;passiveKey=null;}
        string key=$"{action.Label}:{action.Kind}:{action.Command}:{action.Icon}:{origin.X}:{origin.Y}:{custom}";
        if(seconds==0&&passiveKey==key&&window is {IsShown:true})return;passiveKey=seconds==0?key:null;
        if(window==null){window=new();window.Hidden+=ScheduleRelease;}
        if(!custom)action=new GestureAction{Label=ActionNames.Describe(action)};
        window.Show(action,origin,seconds);
    }
    public void Hide(){if(disposed)return;passiveKey=null;window?.Hide();}
    private void ScheduleRelease()
    {
        passiveKey=null;
        if(disposed)return;
        if(release==null){release=new OverlayTimer(Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread());release.IsRepeating=false;release.Interval=TimeSpan.FromSeconds(30);release.Tick+=(_,_)=>ReleaseIdle();}
        release.Stop();release.Start();
    }
    internal void ReleaseIdle(){if(disposed)return;if(window is {IsShown:false} hidden){window=null;hidden.Hidden-=ScheduleRelease;hidden.Dispose();passiveKey=null;}release?.Stop();}
    public void Dispose(){if(disposed)return;disposed=true;release?.Dispose();release=null;if(window!=null){window.Hidden-=ScheduleRelease;window.Dispose();window=null;}passiveKey=null;}
}
