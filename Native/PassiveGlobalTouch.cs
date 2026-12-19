using System;
using System.Linq;
using Microsoft.UI.Dispatching;
using TouchAssistant.Core;
using TouchAssistant.Models;
using TouchAssistant.Services;

namespace TouchAssistant.Native;

// Background observer only. Never claims the desktop pointer target, captures a
// window, suppresses input or emits a replacement touch. Runs on the edge sink UI thread.
internal sealed class PassiveGlobalTouch : IDisposable
{
    private readonly SettingsStore store;
    private readonly DispatcherQueue dispatcher;
    private readonly Func<bool> canObserve;
    private readonly Func<Win32.POINT,bool> reserved;
    private readonly PassiveTouchFrames frames=new();
    private readonly MultiTouchRecognizer recognizer=new();
    private readonly ShapeSequence shapes=new();
    private readonly TapSequence taps=new();
    private readonly OverlayTimer timer;
    private readonly Action<PassiveTouchContact,bool,bool> contact;
    private readonly Action cancel;
    private MultiTouchSettings? options;
    private nint foreground;
    private Win32.RECT bounds;
    private long generation,now,tapDue;
    private double scale=1,tapScale=1;
    private bool inGesture,ignore,holdFired,custom,closed,waitForLiftAfterDisplayChange;
    private MultiTouchRecognizer.Match? match;
    private MultiTouchBinding? shape;
    public event Action<GestureAction,Win32.POINT>? Trigger;

    public PassiveGlobalTouch(SettingsStore store,DispatcherQueue dispatcher,Func<bool> canObserve,Func<Win32.POINT,bool> reserved)
    {
        this.store=store;this.dispatcher=dispatcher;this.canObserve=canObserve;this.reserved=reserved;
        contact=UpdateContact;cancel=CancelSequence;
        timer=new(dispatcher){IsRepeating=false};timer.Tick+=(_,_)=>OnTimer();
        store.Changed+=Changed;
    }

    private void Changed(){if(store.ChangesInclude(SettingsChangeScope.GestureRelay))Reset();}
    public void Reset(){generation++;frames.Reset();CancelSequence();options=null;foreground=0;}
    public void CancelForDisplayChange(){waitForLiftAfterDisplayChange|=frames.Active;Reset();}
    private void CancelSequence(){inGesture=ignore=holdFired=custom=false;match=null;shape=null;recognizer.Reset();shapes.Reset();taps.Reset();tapDue=0;timer.Stop();}
    private bool Available()=>!closed&&canObserve();

    public void Reject(nuint source){frames.Break(source,cancel);}
    public void Consume(nuint source,ReadOnlySpan<PassiveTouchContact> points,long at)
    {
        if(!Available()){Reset();return;}
        if(waitForLiftAfterDisplayChange){
            foreach(var point in points)if(point.Tip!=0)return;
            waitForLiftAfterDisplayChange=false;return;
        }
        var hwnd=Win32.GetForegroundWindow();
        if(foreground!=0&&foreground!=hwnd)Reset();
        foreground=hwnd;
        if(hwnd==0||(!inGesture&&!InputDesktopState.CanInteract()))return;
        now=at;
        frames.Feed(source,points,at,contact,cancel);
        if(!inGesture)return;
        if(frames.Idle){Complete();return;}
        // A hold-before-release is considered only while valid hardware reports
        // continue; a stalled or disconnected stream cannot invent a held action.
        if(!ignore&&!holdFired&&options is { HoldOnRelease:false } set&&
           recognizer.Held(at,set.HoldSeconds*1000,set.MatchStrictness) is {} held&&Find(held)!=null){
            holdFired=true;taps.Reset();tapDue=0;timer.Stop();Emit(held,scale);
        }
    }

    private void UpdateContact(PassiveTouchContact point,bool down,bool up)
    {
        var pos=new Win32.POINT(point.X,point.Y);
        if(!inGesture){
            if(!down)return;
            inGesture=true;ignore=false;holdFired=false;match=null;shape=null;
            options=ApplicationBindings.Gestures(store.Value);
            scale=Win32.Scale(pos);bounds=Win32.Monitor(pos).rcMonitor;
            custom=options.Bindings.Any(b=>b.Gesture=="Custom"&&Enabled(b.Action));
        }
        if(ignore||holdFired||options is not {} set)return;
        // If any contact starts in an owned/edge target, the narrower route owns
        // that sequence; recognizers must never fire two actions for the same touch.
        if((down&&reserved(pos))||point.X<bounds.Left||point.X>=bounds.Right||point.Y<bounds.Top||point.Y>=bounds.Bottom){
            ignore=true;recognizer.Reset();shapes.Reset();taps.Reset();tapDue=0;timer.Stop();return;
        }
        double x=point.X/scale,y=point.Y/scale;
        if(custom)shape=shapes.Feed(point.Id,x,y,down,up,false,now,set);
        match=recognizer.Feed(point.Id,x,y,down,up,false,now,set.MaxSpacing,set.HoldSeconds*1000,set.MatchStrictness);
    }

    private void Complete()
    {
        inGesture=false;
        if(!ignore&&!holdFired&&options is {} set){
            if(shape is {} customMatch){
                taps.Reset();tapDue=0;timer.Stop();
                Emit(customMatch.Action,shapes.EndCenter.X,shapes.EndCenter.Y,scale);
            }else if(match is {} gesture){
                if(taps.Displaced(gesture,now) is {} displaced)Emit(displaced,tapScale);
                tapScale=scale;
                int max=set.Bindings.Any(b=>b.Fingers==gesture.Fingers&&b.Gesture=="TripleTap"&&Enabled(b.Action))?3:
                    set.Bindings.Any(b=>b.Fingers==gesture.Fingers&&b.Gesture=="DoubleTap"&&Enabled(b.Action))?2:1;
                if(taps.Feed(gesture,now,max) is {} result){tapDue=0;timer.Stop();Emit(result,scale);}
                else if(taps.PendingDeadline is long due){tapDue=due;timer.Interval=TimeSpan.FromMilliseconds(Math.Max(1,due-Environment.TickCount64));timer.Start();}
            }
        }
        ignore=holdFired=false;match=null;shape=null;recognizer.Reset();shapes.Reset();
    }

    private void OnTimer(){
        if(!Available()||Win32.GetForegroundWindow()!=foreground){Reset();return;}
        var at=Environment.TickCount64;
        if(taps.Flush(at) is {} delayed){tapDue=0;Emit(delayed,tapScale);}
        else if(tapDue>at){timer.Interval=TimeSpan.FromMilliseconds(tapDue-at);timer.Start();}
    }
    private static bool Enabled(GestureAction action)=>action.Enabled&&action.Kind!=ActionKind.None;
    private MultiTouchBinding? Find(MultiTouchRecognizer.Match result)=>options?.Bindings.FirstOrDefault(
        b=>b.Fingers==result.Fingers&&b.Gesture==result.Gesture&&Enabled(b.Action));
    private void Emit(MultiTouchRecognizer.Match result,double dpi){if(Find(result) is {} binding)Emit(binding.Action,result.X,result.Y,dpi);}
    private void Emit(GestureAction action,double x,double y,double dpi){
        var at=new Win32.POINT((int)Math.Round(x*dpi),(int)Math.Round(y*dpi));
        var epoch=generation;var hwnd=foreground;
        dispatcher.TryEnqueue(()=>{if(epoch==generation&&Available()&&Win32.GetForegroundWindow()==hwnd&&InputDesktopState.CanInteract())Trigger?.Invoke(action,at);});
    }
    public void Dispose(){if(closed)return;Reset();closed=true;store.Changed-=Changed;timer.Dispose();Trigger=null;}
}
