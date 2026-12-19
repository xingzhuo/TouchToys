using System;
using System.Collections.Generic;
using Microsoft.UI.Dispatching;

namespace TouchAssistant.Native;

// Shared, coalesced out-of-context notifications. No global child geometry
// processing and no recurring watchdog. External-only hooks avoid feedback
// from our own overlay SetWindowPos calls.
internal static class WindowChangeEvents
{
    [Flags] internal enum Change { Order=1, Geometry=2, PreviewSource=4 }
    private sealed class Subscription(Change interest, Action callback,Func<nint,uint,bool>? sourceFilter):IDisposable
    {
        internal readonly Change Interest=interest;
        internal readonly Action Callback=callback;
        internal readonly Func<nint,uint,bool>? SourceFilter=sourceFilter;
        internal bool Active=true;
        public void Dispose()
        {
            if(!Active)return;
            Active=false;subscriptions.Remove(this);
            if((Interest&Change.PreviewSource)!=0&&--previewSubscribers==0)ReleaseDestroyHook();
            if(subscriptions.Count==0){generation++;pending=0;queued=false;Release();}
        }
    }
    private static readonly List<Subscription> subscriptions=new();
    private static readonly Win32.WinEventProc callback=Changed;
    private static nint hook,destroyHook;
    private static int previewSubscribers;
    private static DispatcherQueue? queue;
    private static Change pending;
    private static uint generation;
    private static bool queued;
    internal static IDisposable Subscribe(Change interest,Action observer,Func<nint,uint,bool>? sourceFilter=null)
    {
        var s=new Subscription(interest,observer,sourceFilter);subscriptions.Add(s);
        queue??=DispatcherQueue.GetForCurrentThread();
        if(hook==0){
            hook=Win32.SetWinEventHook(0x8002,0x800B,0,callback,0,0,2);
            if(hook==0)Services.Diagnostics.Event("WindowChangeEvents","External window notifications unavailable; no polling fallback");
        }
        if((interest&Change.PreviewSource)!=0&&++previewSubscribers==1&&destroyHook==0){
            destroyHook=Win32.SetWinEventHook(0x8001,0x8001,0,callback,0,0,2);
            if(destroyHook==0)Services.Diagnostics.Event("WindowChangeEvents","Preview source destruction notification unavailable");
        }
        return s;
    }
    private static void ReleaseDestroyHook(){if(destroyHook!=0){if(Win32.UnhookWinEvent(destroyHook))destroyHook=0;else Win32.RecordWindowReleaseFailure();}}
    private static void Release()
    {
        if(hook!=0){if(Win32.UnhookWinEvent(hook))hook=0;else Win32.RecordWindowReleaseFailure();}
        if(hook==0)queue=null;
    }
    private static void Changed(nint source,uint evt,nint hwnd,int obj,int child,uint thread,uint time)
    {
        if(source==0||(source!=hook&&source!=destroyHook)||hwnd==0||obj!=0||child!=0||subscriptions.Count==0)return;
        Change flags=0;
        if(previewSubscribers>0&&evt is (0x8001 or 0x8002 or 0x8003 or 0x800B))
            foreach(var sub in subscriptions)if(sub.Active&&(sub.Interest&Change.PreviewSource)!=0&&sub.SourceFilter?.Invoke(hwnd,evt)==true)flags|=Change.PreviewSource;
        // A destroyed HWND no longer has an ancestor; only its registered preview
        // owner needs this event. Preserve prior order/geometry filtering.
        if(evt==0x8001||Win32.GetAncestor(hwnd,2)!=hwnd){if(flags==0)return;}
        else{
        if(evt is 0x8002 or 0x8003 or 0x8004)
        {
            // Normal windows cannot obscure topmost overlays; do not raise
            // on every ordinary app's show/hide. Reorder may identify parent.
            if(evt==0x8004||(WindowLong.Get(hwnd,-20).ToInt64()&8)!=0)flags|=Change.Order;
        }
        if(evt is 0x8002 or 0x8003 or 0x800A or 0x800B)
        {
            if(hwnd==Win32.GetForegroundWindow()||(WindowLong.Get(hwnd,-20).ToInt64()&8)!=0)flags|=Change.Geometry;
        }
        }
        if(flags==0)return;
        pending|=flags;
        if(queued)return;
        queued=true;uint current=generation;
        if(queue?.TryEnqueue(()=>{
            if(current!=generation)return;
            queued=false;var changes=pending;pending=0;
            foreach(var s in subscriptions.ToArray())if(s.Active&&(s.Interest&changes)!=0)s.Callback();
        })!=true){queued=false;pending=0;}
    }
}
