using System;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using Microsoft.UI.Dispatching;
using TouchAssistant.Models;
using TouchAssistant.Services;
using Windows.Devices.Input;
namespace TouchAssistant.Native;

internal sealed class PhysicalDeviceService:IDisposable
{
    readonly SettingsStore store;readonly DispatcherQueue queue;readonly OverlayTimer poll;
    int desktopResetQueued;long penEpoch;
    bool PenCurrent(long epoch)=>!disposed&&Volatile.Read(ref penEpoch)==epoch;
    readonly uint[] previous=new uint[4];readonly bool[] connected=new bool[4];
    PenButtonListener? pen;volatile bool disposed;bool penAttempted,releaseUnconfirmed;
    readonly System.Threading.CancellationTokenSource penStop=new();
    int pendingPenWaits;System.Threading.Tasks.TaskCompletionSource? penWaitsDone;
    ControllerEventBridge? controller;
    readonly ControllerEventBridge.Sample[] eventSamples=new ControllerEventBridge.Sample[4];
    bool eventUnavailable,eventFault,xinputActive,xinputUnavailable;
    void ResetXbox(){
        App.CurrentApp.CancelGamepadCenterInput();
        var pending=releases.Values.ToArray();releases.Clear();
        foreach(var release in pending){try{release();}catch(Exception error){releaseUnconfirmed=true;Diagnostics.Error(error,"PhysicalKeys.Xbox.Release");}}
        triggers.Clear();chordPending.Clear();
        Array.Clear(previous);Array.Clear(connected);Array.Clear(contexts);
        Array.Clear(eventSamples);Array.Fill(blockedUntilNeutral,true);
        navigationContext=null;navigationOwner=-1;xboxBindings.Clear();
    }
    void StopXbox(){
        xinputActive=false;poll.Stop();
        if(controller is {} old){controller=null;try{old.Dispose();if(!old.Confirmed){eventFault=true;releaseUnconfirmed=true;}}catch(Exception error){eventFault=true;releaseUnconfirmed=true;Diagnostics.Error(error,"PhysicalKeys.Xbox.Stop");}}
        ResetXbox();
    }
    void ControllerFailed(){
        if(disposed)return;
        // Never start a competing fallback after an unconfirmed callback stop.
        eventFault=controller?.Confirmed!=true;if(eventFault)releaseUnconfirmed=true;
        controller=null;ResetXbox();poll.Stop();eventUnavailable=true;
        if(eventFault)Diagnostics.Event("PhysicalKeys.Xbox","GameInput stop unconfirmed; XInput not started");
        else Refresh(); // Only a fully retired native callback can fall back.
    }
    void ControllerSample(ControllerEventBridge.Sample sample){
        if(disposed||controller==null||Volatile.Read(ref desktopResetQueued)!=0)return;
        eventSamples[sample.Slot]=sample;ProcessSamples();
    }
    void DesktopChanged(){if(disposed)return;Interlocked.Increment(ref penEpoch);if(Interlocked.Exchange(ref desktopResetQueued,1)!=0)return;
        if(!queue.TryEnqueue(()=>{Interlocked.Exchange(ref desktopResetQueued,0);if(disposed)return;StopXbox();Refresh();}))Interlocked.Exchange(ref desktopResetQueued,0);
    }
    bool TrySample(uint slot,out State state){
        if(xinputActive)return XInputGetState(slot,out state)==0;
        if(controller==null){state=default;return false;}
        var s=eventSamples[slot];
        state=new State{Pad=new Gamepad{Buttons=s.Buttons,LeftTrigger=s.LeftTrigger,RightTrigger=s.RightTrigger,LX=s.LX,LY=s.LY,RX=s.RX,RY=s.RY}};
        return s.Connected!=0;
    }
    Action<uint>? recording;
    readonly Core.GamepadBindingSnapshot<PhysicalKeyBinding> xboxBindings=new(static b=>b.HasActiveXboxAction,static b=>b.GamepadButtons);
    readonly System.Collections.Generic.Dictionary<(uint,PhysicalKeyBinding),Core.GamepadTriggerState> triggers=new();
    // Press bindings that are prefixes of a longer chord wait briefly so the
    // longer chord can win instead of firing A and AB together.
    readonly System.Collections.Generic.Dictionary<(uint,PhysicalKeyBinding),long> chordPending=new();
    readonly System.Collections.Generic.Dictionary<(uint,PhysicalKeyBinding),Action> releases=new();
    readonly Core.GamepadNavigationState[] navigation=Enumerable.Range(0,4).Select(_=>new Core.GamepadNavigationState()).ToArray();
    object? navigationContext;int navigationOwner=-1;
    readonly object?[] contexts=new object?[4];readonly bool[] blockedUntilNeutral=new bool[4];
    public void RefreshNavigation(){Refresh();if(controller!=null||xinputActive)queue.TryEnqueue(ProcessSamples);}
    public string PenStatus {get;private set;}="未启用笔尾绑定";
    [StructLayout(LayoutKind.Sequential)]struct Gamepad{public ushort Buttons;public byte LeftTrigger,RightTrigger;public short LX,LY,RX,RY;}
    [StructLayout(LayoutKind.Sequential)]struct State{public uint Packet;public Gamepad Pad;}
    [DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    [DllImport("xinput1_4.dll",ExactSpelling=true)]static extern uint XInputGetState(uint index,out State state);

    public PhysicalDeviceService(SettingsStore store){this.store=store;queue=DispatcherQueue.GetForCurrentThread();poll=new OverlayTimer(queue);poll.IsRepeating=false;poll.Tick+=(_,_)=>ProcessSamples();store.Changed+=Changed;DesktopVisibility.Changed+=DesktopChanged;TabletRuntime.Changed+=DesktopChanged;bindingsStamp=System.Text.Json.JsonSerializer.Serialize(store.Value.PhysicalKeys);Refresh();}
    string bindingsStamp="";
    void Changed(){if(disposed||!store.ChangesInclude(SettingsChangeScope.PhysicalInput))return;Interlocked.Increment(ref penEpoch);queue.TryEnqueue(()=>{if(disposed)return;var stamp=System.Text.Json.JsonSerializer.Serialize(store.Value.PhysicalKeys);if(stamp==bindingsStamp)return;bindingsStamp=stamp;xboxBindings.Clear();if(!disposed){foreach(var release in releases.Values)release();releases.Clear();triggers.Clear();chordPending.Clear();Array.Fill(blockedUntilNeutral,true);Refresh();}});}
    void Refresh(){
        if(disposed)return;
        bool xbox=App.CurrentApp.GamepadNavigationContext!=null||recording!=null||store.Value.PhysicalKeys.Any(b=>b.HasActiveXboxAction);

        if(!xbox||DesktopVisibility.Locked||TabletRuntime.InputPaused||!InputDesktopState.CanInteract()){StopXbox();}
        else if(!eventFault&&controller==null&&!xinputActive){
            ResetXbox();
            if(!eventUnavailable){
                controller=ControllerEventBridge.Start(queue,ControllerSample,ControllerFailed,out bool safeFallback);
                if(controller==null){eventUnavailable=true;eventFault=!safeFallback;}
                else Diagnostics.Event("PhysicalKeys.Xbox","Native GameInput event source active");
            }
            // Production still uses the baseline's XInput until GameInput parity
            // is accepted. Poll only while bindings, recording or navigation need it.
            if(controller==null&&!eventFault&&!xinputUnavailable){
                xinputActive=true;
                Diagnostics.Event("PhysicalKeys.Xbox","XInput compatibility source active");
                poll.Interval=TimeSpan.FromMilliseconds(Core.GamepadTiming.XInputFirstSampleMs);
                poll.Start();
            }
        }
        bool wantsPen=store.Value.PhysicalKeys.Any(b=>b.Source=="PenTail"&&b.HasActiveAction);
        if(wantsPen&&!penAttempted){penAttempted=true;try{
            if(!Windows.Foundation.Metadata.ApiInformation.IsTypePresent("Windows.Devices.Input.PenButtonListener")){PenStatus="系统不支持笔尾事件";return;}
            pen=PenButtonListener.GetDefault();pen.TailButtonClicked+=Clicked;pen.TailButtonDoubleClicked+=DoubleClicked;pen.TailButtonLongPressed+=LongPressed;pen.IsSupportedChanged+=SupportChanged;UpdatePenStatus();
        }catch(Exception error){PenStatus="笔尾事件不可用";Diagnostics.Error(error,"PhysicalKeys.Pen");}}
    }
    void UpdatePenStatus(){try{PenStatus=pen?.IsSupported()==true?"系统支持笔尾事件，待设备实测":"当前设备或系统设置不支持笔尾事件";}catch(Exception error){PenStatus="笔尾事件不可用";Diagnostics.Error(error,"PhysicalKeys.Pen");}Diagnostics.State("PhysicalKeys.Pen",PenStatus);}
    void SupportChanged(PenButtonListener sender,object args)=>queue.TryEnqueue(()=>{if(!disposed)UpdatePenStatus();});
    void Clicked(PenButtonListener sender,PenTailButtonClickedEventArgs args)=>PenEvent("Click");
    void DoubleClicked(PenButtonListener sender,PenTailButtonDoubleClickedEventArgs args)=>PenEvent("DoubleClick");
    void LongPressed(PenButtonListener sender,PenTailButtonLongPressedEventArgs args)=>PenEvent("LongPress");
    string lastPenGesture="",lastPenSource="";long lastPenAt;
    [DllImport("user32")]static extern short GetAsyncKeyState(int key);
    internal void GlobalPenEvent(string gesture,string source="Hotkey"){
        if(disposed)return;long epoch=Volatile.Read(ref penEpoch);
        queue.TryEnqueue(async()=>{
            if(!PenCurrent(epoch))return;pendingPenWaits++;
            try{
                for(int wait=0;wait<20&&PenCurrent(epoch)&&((GetAsyncKeyState(0x5B)|GetAsyncKeyState(0x5C))&0x8000)!=0;wait++)await System.Threading.Tasks.Task.Delay(10,penStop.Token);
                if(!PenCurrent(epoch))return;
                if(((GetAsyncKeyState(0x5B)|GetAsyncKeyState(0x5C))&0x8000)!=0){Diagnostics.Event("PhysicalKeys.PenGlobal","Skipped while Windows key is held");return;}
                PenEvent(gesture,source,epoch);
            }catch(OperationCanceledException) when(disposed){}catch(Exception error){releaseUnconfirmed=true;Diagnostics.Error(error,"PhysicalKeys.PenGlobal.Wait");}
            finally{if(--pendingPenWaits==0)penWaitsDone?.TrySetResult();}
        });
    }
    void PenEvent(string gesture,string source="WinRT",long? capturedEpoch=null){if(disposed)return;long epoch=capturedEpoch??Volatile.Read(ref penEpoch);queue.TryEnqueue(()=>{
        if(!PenCurrent(epoch)||DesktopVisibility.Locked||TabletRuntime.InputPaused||!InputDesktopState.CanInteract())return;
        long now=Environment.TickCount64;if(gesture==lastPenGesture&&source!=lastPenSource&&now-lastPenAt<300)return;lastPenGesture=gesture;lastPenSource=source;lastPenAt=now;
        Diagnostics.Event("PhysicalKeys.Pen","Event="+gesture+"; Source="+source);
        foreach(var binding in store.Value.PhysicalKeys.Where(b=>b.Source=="PenTail"&&b.HasActiveAction&&b.PenGesture==gesture).ToArray())App.CurrentApp.BeginPhysicalKey(binding.Action,binding.WheelConfirmWithA);
    });}
    void ProcessSamples(){
        if(disposed||Volatile.Read(ref desktopResetQueued)!=0||(controller==null&&!xinputActive))return;
        try{
            var currentContext=App.CurrentApp.GamepadNavigationContext;if(!ReferenceEquals(currentContext,navigationContext)){navigationContext=currentContext;navigationOwner=-1;}
            bool allowed=!DesktopVisibility.Locked&&!TabletRuntime.InputPaused&&InputDesktopState.CanInteract();
            if(!allowed){StopXbox();return;}
            bool anyConnected=false;
            long? deadline=null;
            void Due(long? value){if(value.HasValue&&(!deadline.HasValue||value.Value<deadline.Value))deadline=value;}
            for(uint slot=0;slot<4;slot++){
                if(!TrySample(slot,out var state)){if(!connected[slot])continue;foreach(var key in releases.Keys.Where(k=>k.Item1==slot).ToArray()){releases[key]();releases.Remove(key);}if(navigationOwner==slot){App.CurrentApp.CancelGamepadCenterInput();navigationOwner=-1;}previous[slot]=0;connected[slot]=false;contexts[slot]=null;foreach(var key in triggers.Keys.Where(k=>k.Item1==slot).ToArray())triggers.Remove(key);foreach(var key in chordPending.Keys.Where(k=>k.Item1==slot).ToArray())chordPending.Remove(key);continue;}
                anyConnected=true;
                uint buttons=Core.PhysicalGamepadGesture.Buttons(state.Pad.Buttons,state.Pad.LeftTrigger,state.Pad.RightTrigger);

                uint before=previous[slot];previous[slot]=buttons;
                if(!connected[slot]){
                    connected[slot]=true;
                    // The initial neutral event may be the only reading until
                    // the next press. Do not require an extra neutral poll.
                    blockedUntilNeutral[slot]=buttons!=0||Core.GamepadNavigationState.Direction(0,state.Pad.LX,state.Pad.LY)>=0||Core.GamepadNavigationState.Direction(0,state.Pad.RX,state.Pad.RY)>=0;
                    Diagnostics.Event("PhysicalKeys.Xbox","Connected slot="+slot);continue;
                }
                if(recording!=null){if(buttons!=0&&(buttons&~before)!=0)recording(buttons);continue;}
                short stickX=state.Pad.LX,stickY=state.Pad.LY;if(Core.GamepadNavigationState.Direction(0,stickX,stickY)<0){stickX=state.Pad.RX;stickY=state.Pad.RY;}
                var context=App.CurrentApp.GamepadNavigationContext;
                if(!ReferenceEquals(contexts[slot],context)){contexts[slot]=context;navigation[slot]=new();}
                if(blockedUntilNeutral[slot]){if(buttons==0&&Core.GamepadNavigationState.Direction(0,stickX,stickY)<0){blockedUntilNeutral[slot]=false;foreach(var key in triggers.Keys.Where(k=>k.Item1==slot).ToArray())triggers.Remove(key);foreach(var key in chordPending.Keys.Where(k=>k.Item1==slot).ToArray())chordPending.Remove(key);foreach(var key in releases.Keys.Where(k=>k.Item1==slot).ToArray()){releases[key]();releases.Remove(key);}}continue;}
                long now=Environment.TickCount64;
                uint reserved=0;bool bindingTriggered=false;
                var bindings=xboxBindings.Capture(store.Value.PhysicalKeys);
                foreach(var binding in bindings){
                    if(!binding.HasActiveXboxAction)continue;
                    var key=(slot,binding);bool down=Core.PhysicalGamepadGesture.Matches(binding.GamepadButtons,buttons);
                    if(!down&&releases.Remove(key,out var release)){release();bindingTriggered=true;context=App.CurrentApp.GamepadNavigationContext;}
                    bool wheelCenterA=binding.GamepadButtons==0x1000&&App.CurrentApp.CapturesUnselectedXboxWheelA(context);
                    bool active=(!wheelCenterA&&(context==null||App.CurrentApp.IsNavigationToggle(binding.Action)))||releases.ContainsKey(key);
                    if(!active){chordPending.Remove(key);if(!triggers.TryGetValue(key,out var suppressed))triggers[key]=suppressed=new();suppressed.Feed(down,binding.XboxTrigger,now,(int)(binding.HoldSeconds*1000));continue;}
                    if(down)reserved|=binding.GamepadButtons;
                    // A Press binding that is a prefix of another configured chord
                    // waits for the longer chord. If the other button arrives, the
                    // longer binding fires and this prefix is discarded.
                    // Only unsettled presses or a pending release consume chord
                    // queries. Already-held/non-pending neutral bindings cannot
                    // enter the old prefix branch, so no query is necessary.
                    bool prefix=false,supersetDown=false;
                    if((binding.XboxTrigger=="Press"||binding.XboxTrigger=="LongPress")&&
                       (down||chordPending.ContainsKey(key))&&
                       (!triggers.TryGetValue(key,out var existingTrigger)||!existingTrigger.IsDown))
                        (prefix,supersetDown)=xboxBindings.Chord(bindings,binding,buttons);
                    if(prefix){
                        if(down){
                            if(!chordPending.ContainsKey(key))chordPending[key]=now;
                            if(supersetDown){chordPending.Remove(key);continue;}
                            if(now-chordPending[key]<Core.GamepadTiming.ChordSettleMs){Due(chordPending[key]+Core.GamepadTiming.ChordSettleMs);continue;}
                            chordPending.Remove(key);
                        }else if(chordPending.Remove(key,out _)){
                            if(binding.XboxTrigger=="Press"&&!supersetDown&&triggers.TryGetValue(key,out var pendingTrigger)&&pendingTrigger.Feed(true,binding.XboxTrigger,now,(int)(binding.HoldSeconds*1000))){
                                App.CurrentApp.BeginPhysicalKey(binding.Action,binding.WheelConfirmWithA,fromGamepad:true);bindingTriggered=true;
                            }
                            continue;
                        }
                    }
                    if(!triggers.TryGetValue(key,out var trigger))triggers[key]=trigger=new();
                    if(trigger.Feed(down,binding.XboxTrigger,now,(int)(binding.HoldSeconds*1000))){
                        var cancel=App.CurrentApp.BeginPhysicalKey(binding.Action,binding.WheelConfirmWithA,fromGamepad:true);if(binding.XboxTrigger=="LongPress"&&binding.CancelOnRelease)releases[key]=cancel;bindingTriggered=true;
                    }
                    Due(trigger.NextDeadline(binding.XboxTrigger,(int)(binding.HoldSeconds*1000)));
                }
                if(context!=null&&ReferenceEquals(context,App.CurrentApp.GamepadNavigationContext)&&!bindingTriggered){uint navigationButtons=buttons&~reserved;int direction=Core.GamepadNavigationState.Direction(navigationButtons,stickX,stickY);if(navigationOwner<0&&(direction>=0||navigationButtons!=0))navigationOwner=(int)slot;if(navigationOwner!=slot)continue;App.CurrentApp.NavigateGamepad(direction,navigationButtons&~before,navigation[slot].Move(direction,now),navigation[slot].RepeatTriggers(navigationButtons,now),navigationButtons);Due(navigation[slot].NextDeadline());}
            }
            if(!connected[0]&&!connected[1]&&!connected[2]&&!connected[3])xboxBindings.Clear();
            poll.Stop();
            if(xinputActive)Due(Environment.TickCount64+(anyConnected?Core.GamepadTiming.XInputConnectedPollMs:Core.GamepadTiming.XInputDiscoveryPollMs));
            if((controller!=null||xinputActive)&&deadline is long due){
                poll.Interval=TimeSpan.FromMilliseconds(Math.Max(Core.GamepadTiming.MinimumScheduleMs,due-Environment.TickCount64));
                poll.Start();
            }
        }catch(Exception error){
            bool xinputFailed=xinputActive;
            StopXbox();
            if(xinputFailed)xinputUnavailable=true;else eventFault=true;
            Diagnostics.Error(error,"PhysicalKeys.Xbox");
        }
    }
    public IDisposable RecordGamepad(Action<uint> callback){if(disposed)return new Recording(()=>{});App.CurrentApp.CancelGamepadCenterInput();recording=callback;Refresh();return new Recording(()=>{if(recording==callback){recording=null;Refresh();}});}
    sealed class Recording:IDisposable{Action? end;public Recording(Action end)=>this.end=end;public void Dispose(){var action=end;end=null;action?.Invoke();}}
    public static string DescribeButtons(uint mask){var labels=new[]{(1u,"↑"),(2u,"↓"),(4u,"←"),(8u,"→"),(0x10u,"Menu"),(0x20u,"View"),(0x40u,"LS"),(0x80u,"RS"),(0x100u,"LB"),(0x200u,"RB"),(0x1000u,"A"),(0x2000u,"B"),(0x4000u,"X"),(0x8000u,"Y"),(0x10000u,"LT"),(0x20000u,"RT")};return string.Join(" + ",labels.Where(p=>(mask&p.Item1)!=0).Select(p=>p.Item2));}
    private void Retire(Action release){try{release();}catch(Exception error){releaseUnconfirmed=true;Diagnostics.Error(error,"PhysicalKeys.Device.Release");}}
    public void Dispose(){
        if(disposed)return;disposed=true;Interlocked.Increment(ref penEpoch);poll.Dispose();store.Changed-=Changed;DesktopVisibility.Changed-=DesktopChanged;TabletRuntime.Changed-=DesktopChanged;
        Retire(penStop.Cancel);recording=null;Retire(StopXbox);
        if(pen is {} old){pen=null;Retire(()=>old.TailButtonClicked-=Clicked);Retire(()=>old.TailButtonDoubleClicked-=DoubleClicked);Retire(()=>old.TailButtonLongPressed-=LongPressed);Retire(()=>old.IsSupportedChanged-=SupportChanged);}
    }
    internal async System.Threading.Tasks.Task<bool> ConfirmExitAsync(){
        Dispose();
        if(pendingPenWaits!=0){penWaitsDone??=new(System.Threading.Tasks.TaskCreationOptions.RunContinuationsAsynchronously);try{await penWaitsDone.Task.WaitAsync(TimeSpan.FromSeconds(2));}catch(TimeoutException){releaseUnconfirmed=true;}}
        if(pendingPenWaits==0)Retire(penStop.Dispose);
        bool clean=!releaseUnconfirmed&&!eventFault&&pendingPenWaits==0&&!poll.IsRunning&&!xinputActive&&controller==null&&pen==null&&releases.Count==0;
        Diagnostics.State("OriginalHost.PhysicalDevicesExit",clean?"Confirmed":"Unconfirmed");return clean;
    }
}
