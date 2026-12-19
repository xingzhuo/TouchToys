using System;
using System.Collections.Generic;
using Microsoft.UI.Dispatching;

namespace TouchAssistant.Native;

// One out-of-context foreground hook on the original UI thread. No worker,
// polling, extra HWND or native/managed duplicate listener. Each consumer
// owns a subscription, not a second OS hook.
internal static class ForegroundEvents
{
    private sealed class Subscription : IDisposable
    {
        internal readonly Action<nint> Callback;
        internal bool Active=true;
        internal Subscription(Action<nint> callback)=>Callback=callback;
        public void Dispose(){
            if(!Active)return;
            Active=false;
            subscriptions.Remove(this);
            if(subscriptions.Count!=0)return;
            generation++;
            queued=false;
            // Keep the callback rooted and the handle recorded if unhook fails.
            // A later subscription may reuse it, never install a second hook.
            ReleaseHook();
        }
    }
    private static readonly List<Subscription> subscriptions=new();
    private static readonly Win32.WinEventProc callback=Changed;
    private static DispatcherQueue? queue;
    private static nint hook;
    private static uint generation;
    private static bool queued,closing,releaseFault;
    internal static void BeginHostExit(){closing=true;generation++;queued=false;}
    internal static bool ConfirmHostExit(){BeginHostExit();foreach(var item in subscriptions.ToArray())item.Dispose();ReleaseHook();return !releaseFault&&hook==0&&subscriptions.Count==0;}
    private static void ReleaseHook(){if(hook!=0){if(Win32.UnhookWinEvent(hook))hook=0;else releaseFault=true;}if(hook==0)queue=null;}
    public static IDisposable Subscribe(Action<nint> observer){
        var subscription=new Subscription(observer);if(closing){subscription.Active=false;return subscription;}
        queue??=DispatcherQueue.GetForCurrentThread();
        subscriptions.Add(subscription);
        if(hook==0)hook=Win32.SetWinEventHook(3,3,0,callback,0,0,0);
        return subscription;
    }
    private static void Changed(nint source,uint e,nint w,int obj,int child,uint thread,uint ms){
        if(closing||source!=hook||hook==0||obj!=0||child!=0||subscriptions.Count==0||queued)return;
        queued=true;
        uint current=generation;
        if(queue?.TryEnqueue(()=>{
            if(closing||current!=generation)return;
            queued=false;
            // Latest actual foreground, not a stale queued HWND.
            var foreground=Win32.GetForegroundWindow();
            foreach(var subscription in subscriptions.ToArray())
                if(subscription.Active)subscription.Callback(foreground);
        })!=true)queued=false;
    }
}