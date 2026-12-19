using System;
using System.Collections.Generic;
using System.Linq;
using Microsoft.UI.Dispatching;
namespace TouchAssistant.Native;
// One held-key owner table for every overlay. Modifiers and mouse buttons stay down;
// ordinary keys and wheel impulses repeat until the final owner releases them.
internal static class KeyboardInput
{
    private static readonly Dictionary<int,int> owners=new();
    private static readonly Dictionary<int,long> due=new();
    private static readonly GamepadKeyboard sender=new();
    private static DispatcherQueue? ownerQueue;
    private static readonly Core.InputDispatch delivery=new(error=>{TouchAssistant.Services.Diagnostics.Error(error,"Input.Send");ownerQueue?.TryEnqueue(()=>ReleaseAll());});
    static KeyboardInput(){delivery.Post(()=>{});}
    public static System.Threading.Tasks.Task DrainAsync()=>delivery.Drain();
    private static OverlayTimer? timer;
    private static long inputGeneration;
    private static long InputGeneration=>System.Threading.Volatile.Read(ref inputGeneration);
    private static bool lockHeld;
    private static bool CanEmit(long generation)=>!closing&&generation==InputGeneration&&!DesktopVisibility.Locked&&InputDesktopState.CanInteract();
    private static volatile bool closing;
    private static readonly System.Threading.CancellationTokenSource closingSignal=new();
    private static int activeTaps;
    private static System.Threading.Tasks.TaskCompletionSource? tapsFinished;
    internal static void BeginHostExit(){if(closing)return;closing=true;GamepadInputLanguage.BeginHostExit();timer?.Dispose();closingSignal.Cancel();}
    internal static async System.Threading.Tasks.Task<bool> StopForHostExitAsync(){
        BeginHostExit();bool tapsClean=true;
        if(activeTaps!=0){tapsFinished??=new(System.Threading.Tasks.TaskCreationOptions.RunContinuationsAsynchronously);try{await tapsFinished.Task.WaitAsync(TimeSpan.FromSeconds(2));}catch(TimeoutException){tapsClean=false;}}
        ReleaseAll();
        var finished=delivery.Complete(()=>{if(!sender.ReleaseTrackedForHostExit())throw new InvalidOperationException("Tracked keyboard/mouse release unconfirmed.");});
        bool clean=false;try{clean=await finished.WaitAsync(TimeSpan.FromSeconds(2));}catch(TimeoutException){}
        return clean&&tapsClean;
    }
    private static Action<IReadOnlyList<int>,bool>? testSend;
    private static readonly Dictionary<int,long> releasedAt=new();internal static int MinimumNeutralMs{get;set;}=22;
    internal static Action<int[],bool,long>? Observed;
    private static void GuardExitDesktop(){if(closing&&(DesktopVisibility.Locked||!InputDesktopState.CanInteract()))throw new InvalidOperationException("Input exit desktop unavailable.");}
    private static void Send(IReadOnlyList<int> keys,bool down,bool repeat=false,Action? beforeDown=null){if(keys.Count==0)return;if(testSend!=null){testSend(keys,down);return;}ownerQueue??=DispatcherQueue.GetForCurrentThread();var copy=keys.ToArray();long generation=InputGeneration;delivery.Post(()=>{if(down){long wait=0;long now=Environment.TickCount64;foreach(int key in copy)if(releasedAt.TryGetValue(key,out long at))wait=Math.Max(wait,MinimumNeutralMs-(now-at));if(wait>0){if(!CanEmit(generation))return;System.Threading.Thread.Sleep((int)wait);}if(!CanEmit(generation))return;}GuardExitDesktop();if(!down)sender.ReleaseTracked(copy);else{beforeDown?.Invoke();sender.Send(copy,true);}if(!down)foreach(int key in copy)releasedAt[key]=Environment.TickCount64;Observed?.Invoke(copy,down,Environment.TickCount64);},repeat);}
    internal static bool Repeats(int key)=>key is not (0x10 or 0x11 or 0x12 or 0x5b or 0x5c or 0x14 or 0x90 or 0x91) && key is not (>=0xa0 and <=0xa5) && key is not (>=0x201 and <=0x203);
    public static void Held(IReadOnlyList<int> keys,bool down)=>Held(keys,down,null);
    private static void Held(IReadOnlyList<int> keys,bool down,Action? beforeDown)
    {
        if(closing&&down)return;
        if(IsLockShortcut(keys)){if(down&&!lockHeld){_=LockShortcutAsync();lockHeld=true;}else if(!down)lockHeld=false;return;}
        var distinct=keys.Distinct().ToArray();var changed=distinct.Where(k=>down?!owners.ContainsKey(k):owners.GetValueOrDefault(k)==1).ToArray();
        Send(changed,down,beforeDown:beforeDown);
        foreach(int key in distinct){int count=owners.GetValueOrDefault(key)+(down?1:-1);if(count<=0){owners.Remove(key);due.Remove(key);}else{owners[key]=count;if(down&&count==1&&Repeats(key))due[key]=Environment.TickCount64+(key>=0x204?80:350);}}
        if(closing||due.Count==0){timer?.Stop();return;}if(timer==null){timer=new OverlayTimer(DispatcherQueue.GetForCurrentThread());timer.Interval=TimeSpan.FromMilliseconds(40);timer.Tick+=(_,_)=>Repeat();}timer.Start();
    }
    private static void Repeat(){if(closing)return;try{long now=Environment.TickCount64;var keys=due.Where(p=>p.Value<=now).Select(p=>p.Key).ToArray();if(keys.Length==0)return;Send(keys,true,true);foreach(int key in keys)due[key]=now+(key>=0x204?80:40);}catch(Exception error){timer?.Stop();TouchAssistant.Services.Diagnostics.Error(error,"Input.Repeat");try{ReleaseAll();}catch{}}}
    internal static bool IsLockShortcut(IReadOnlyList<int> keys){
        var distinct=keys.Distinct().ToArray();
        return distinct.Length==2&&distinct.Contains(0x4C)&&(distinct.Contains(0x5B)||distinct.Contains(0x5C));
    }
    private static System.Threading.Tasks.Task LockShortcutAsync(){
        if(closing)return System.Threading.Tasks.Task.FromCanceled(new System.Threading.CancellationToken(true));
        ReleaseAll();
        long generation=InputGeneration;
        var done=new System.Threading.Tasks.TaskCompletionSource(System.Threading.Tasks.TaskCreationOptions.RunContinuationsAsynchronously);
        if(!delivery.Post(()=>{
            try{
                if(!CanEmit(generation)){done.TrySetCanceled();return;}
                if(!sender.ReleaseTrackedForHostExit())throw new InvalidOperationException("Tracked input release before lock unconfirmed.");
                if(!CanEmit(generation)){done.TrySetCanceled();return;}
                if(!Win32.LockWorkStation())throw new System.ComponentModel.Win32Exception(System.Runtime.InteropServices.Marshal.GetLastWin32Error());
                done.TrySetResult();
            }catch(Exception error){done.TrySetException(error);throw;}
        }))done.TrySetCanceled();
        return done.Task;
    }
    internal static System.Threading.Tasks.Task ShortcutAsync(IReadOnlyList<int> keys){
        if(IsLockShortcut(keys))return LockShortcutAsync();
        if(closing)return System.Threading.Tasks.Task.FromCanceled(new System.Threading.CancellationToken(true));
        ownerQueue??=DispatcherQueue.GetForCurrentThread();
        var copy=keys.Distinct().ToArray();if(copy.Length==0)return System.Threading.Tasks.Task.CompletedTask;
        var held=owners.Keys.ToArray();long generation=InputGeneration;
        var done=new System.Threading.Tasks.TaskCompletionSource(System.Threading.Tasks.TaskCreationOptions.RunContinuationsAsynchronously);
        var language=copy.Any(k=>k>0&&k<256)?GamepadInputLanguage.Preserve():null;
        if(!delivery.Post(()=>{
            try{
                using(language){
                    if(!CanEmit(generation)){done.TrySetCanceled();return;}
                    if(held.Length>0)sender.ReleaseTracked(held);
                    if(!CanEmit(generation)){done.TrySetCanceled();return;}
                    // One ordered batch down, a real hold interval, reverse tracked release.
                    // A foreground change caused by the shortcut itself is not a failure.
                    try{language?.MarkAttempted();sender.Send(copy,true);System.Threading.Thread.Sleep(45);}
                    finally{GuardExitDesktop();sender.ReleaseTracked(copy);}
                    if(held.Length>0&&CanEmit(generation))sender.Send(held,true);
                }
                done.TrySetResult();
            }catch(Exception error){done.TrySetException(error);throw;}
        })){language?.Dispose();done.TrySetCanceled();}
        return done.Task;
    }
    public static void Tap(IReadOnlyList<int> keys){if(closing)return;if(IsLockShortcut(keys)){_=LockShortcutAsync();return;}var language=keys.Any(k=>k>0&&k<256)?GamepadInputLanguage.Preserve():null;try{Send(keys,true,beforeDown:language==null?null:language.MarkAttempted);Send(keys.Where(k=>!owners.ContainsKey(k)).ToArray(),false);}finally{if(language!=null&&!delivery.Post(language.Dispose))language.Dispose();}}
    internal static async System.Threading.Tasks.Task TapAsync(IReadOnlyList<int> keys,int holdMs=40){
        if(IsLockShortcut(keys)){await LockShortcutAsync();return;}
        if(closing)return;
        var language=keys.Any(k=>k>0&&k<256)?GamepadInputLanguage.Preserve():null;
        activeTaps++;
        try{try{Held(keys,true,language==null?null:language.MarkAttempted);await System.Threading.Tasks.Task.Delay(Math.Max(1,holdMs),closingSignal.Token);}catch(OperationCanceledException) when(closing){}finally{try{Held(keys,false);}finally{if(language!=null&&!delivery.Post(language.Dispose))language.Dispose();}}await delivery.Drain();}
        finally{if(--activeTaps==0)tapsFinished?.TrySetResult();}
    }
    internal static async System.Threading.Tasks.Task CheckRepeatAsync(){if(owners.Count!=0)throw new InvalidOperationException("测试前存在按住输入");var events=new List<(int[] Keys,bool Down)>();testSend=(keys,down)=>events.Add((keys.ToArray(),down));try{Held(new[]{0x11,0x21},true);await System.Threading.Tasks.Task.Delay(450);if(events.Count(e=>e.Down&&e.Keys.Contains(0x21))<2||events.Count(e=>e.Down&&e.Keys.Contains(0x11))!=1)throw new InvalidOperationException("按键重复或修饰键保持错误");Held(new[]{0x11,0x21},false);int stopped=events.Count;await System.Threading.Tasks.Task.Delay(100);if(events.Count!=stopped)throw new InvalidOperationException("释放后仍在重复");events.Clear();Held(new[]{0x204},true);await System.Threading.Tasks.Task.Delay(220);Held(new[]{0x204},false);if(events.Count(e=>e.Down&&e.Keys.Contains(0x204))<3)throw new InvalidOperationException("滚轮没有连续触发");Held(new[]{0x201},true);Held(new[]{0x201},true);Held(new[]{0x201},false);if(!owners.ContainsKey(0x201))throw new InvalidOperationException("共享鼠标键过早释放");Held(new[]{0x201},false);}finally{ReleaseAll();testSend=null;}}
    internal static async System.Threading.Tasks.Task<string> MeasureDoubleTapAsync()
    {
        var events=new List<(bool Down,long At)>();var gate=new object();long start=Environment.TickCount64;
        Observed=(keys,down,at)=>{lock(gate)events.Add((down,at));};
        try{
            Held(new[]{0x87},true);await System.Threading.Tasks.Task.Delay(5);
            Held(new[]{0x87},false);await System.Threading.Tasks.Task.Delay(5);
            Held(new[]{0x87},true);await System.Threading.Tasks.Task.Delay(5);
            Held(new[]{0x87},false);await System.Threading.Tasks.Task.Delay(120);
            lock(gate){var down1=events.FirstOrDefault(e=>e.Down);var up1=events.FirstOrDefault(e=>!e.Down);var down2=events.Where(e=>e.Down).Skip(1).FirstOrDefault();var up2=events.Where(e=>!e.Down).Skip(1).FirstOrDefault();return $"events={events.Count}; firstDownMs={down1.At-start}; releaseGapMs={(down2.At>0&&up1.At>0?down2.At-up1.At:-1)}; secondReleaseMs={(up2.At>0&&down2.At>0?up2.At-down2.At:-1)}";}
        }finally{Observed=null;ReleaseAll();}
    }
    public static void Wheel(int amount,bool horizontal=false){if(!closing){long generation=InputGeneration;delivery.Post(()=>{if(CanEmit(generation))SendWheel(amount,horizontal);});}}
    private static readonly object motionGate=new();private static int motionX,motionY;private static bool motionPending;
    public static void Move(int x,int y){if(closing||(x==0&&y==0))return;long generation;lock(motionGate){generation=InputGeneration;motionX=Math.Clamp(motionX+x,-2000,2000);motionY=Math.Clamp(motionY+y,-2000,2000);if(motionPending)return;motionPending=true;}delivery.Post(()=>{int dx,dy;lock(motionGate){if(generation!=InputGeneration)return;dx=motionX;dy=motionY;motionX=motionY=0;motionPending=false;}if(!CanEmit(generation))return;GuardExitDesktop();var input=new Win32.INPUT{type=0,data=new(){mi=new(){dx=dx,dy=dy,dwFlags=1}}};if(Win32.SendInput(1,ref input,Win32.InputSize)!=1)throw new InvalidOperationException("Windows 未接收鼠标移动。");});}
    private static void SendWheel(int amount,bool horizontal){GuardExitDesktop();var packet=new Win32.INPUT{type=0,data=new(){mi=new(){dwFlags=horizontal?0x1000u:0x800u,mouseData=unchecked((uint)amount)}}};if(Win32.SendInput(1,ref packet,Win32.InputSize)!=1)throw new InvalidOperationException("Windows 未接收鼠标滚轮输入。");}
    public static void ReleaseAll(){lockHeld=false;lock(motionGate){System.Threading.Interlocked.Increment(ref inputGeneration);motionX=motionY=0;motionPending=false;}timer?.Stop();Send(owners.Keys.ToArray(),false);owners.Clear();due.Clear();}
}
