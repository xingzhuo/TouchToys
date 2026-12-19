using System;
using System.Threading.Tasks;
namespace TouchAssistant.UI;
internal interface IControlCenterBackend {
    bool ActionsAvailable {get;}
    TouchAssistant.Native.NativeSettingsClient.AudioState? AudioState {get;}
    bool? EnergySaver {get;}
    bool? RotationLocked {get;}
    int? Brightness {get;}
    byte MediaCapabilities {get;}
    string MediaTitle {get;}
    Task ExecuteMediaAsync(string operation);
    Task SetBrightnessAsync(int level);
    Task RefreshSystemAsync();
    Task SetAudioAsync(int? level=null,bool? muted=null);
    bool DialVisible {get;}
    bool DialAvailable {get;}
    bool? OverlayEnabled(int component);
    Task RefreshRuntime();
    void CancelPending();
    Task StartEventsAsync(Action<Core.CenterState> changed);
    Task ToggleDialAsync();
    Task ToggleOverlayAsync(int component);
    Task Run(Func<Task> action);
    void Run(Action action);
    void ToggleTouchpad();
    void ToggleTouchKeyboard();

    void ToggleGamepad();
    void ShowScanner();
    void OpenSettings(string? feature=null);
    void FunctionState(string name,bool enabled,string glyph);
    void Report(string message);
}
internal sealed class LegacyControlCenterBackend : IControlCenterBackend {
    private App Owner=>App.CurrentApp;
    public bool ActionsAvailable=>true;
    public TouchAssistant.Native.NativeSettingsClient.AudioState? AudioState=>null;
    public bool? EnergySaver=>null;
    public bool? RotationLocked=>null;
    public int? Brightness=>null;
    public byte MediaCapabilities=>0;
    public string MediaTitle=>string.Empty;
    public Task ExecuteMediaAsync(string operation)=>Task.CompletedTask;
    public Task SetBrightnessAsync(int level)=>Task.CompletedTask;
    public Task RefreshSystemAsync()=>Task.CompletedTask;
    public Task SetAudioAsync(int? level=null,bool? muted=null)=>Task.CompletedTask;
    public bool DialVisible=>Owner.DialVisible;
    public bool DialAvailable=>true;
    public bool? OverlayEnabled(int component)=>null;
    public Task RefreshRuntime()=>Task.CompletedTask;
    public void CancelPending(){}
    public Task StartEventsAsync(Action<Core.CenterState> changed)=>Task.CompletedTask;
    public Task ToggleDialAsync(){Owner.ShowDial();return Task.CompletedTask;}
    public Task ToggleOverlayAsync(int component)=>Task.CompletedTask;
    public Task Run(Func<Task> action)=>Owner.FromControlCenter(action);
    public void Run(Action action)=>Owner.FromControlCenter(action);
    public void ToggleTouchpad()=>Owner.ToggleTouchpad();
    public void ToggleTouchKeyboard()=>Owner.ToggleTouchKeyboard();

    public void ToggleGamepad()=>Owner.ToggleGamepad(true);
    public void ShowScanner()=>Owner.ShowScanner();
    public void OpenSettings(string? feature=null){if(feature==null)Owner.OpenSettings();else Owner.OpenFeatureSettings(feature);}
    public void FunctionState(string name,bool enabled,string glyph)=>Owner.FunctionState(name,enabled,glyph);
    public void Report(string message)=>Owner.Report(message);
}
// Acceptance visual host: existing control tree, no input or OS mutation.
// Native IPC commands will be admitted individually, not by enabling this gate.
internal sealed class IsolatedControlCenterBackend : IControlCenterBackend {
    private readonly Action<string> report;
    private readonly Action<string?>? openSettings;
    private readonly Func<bool,bool>? requestDial;
    private readonly System.Threading.CancellationTokenSource lifetime=new();
    private readonly TouchAssistant.Native.NativeOwnerLifetime? owner;
    public IsolatedControlCenterBackend(Action<string> report,Action<string?>? openSettings=null,Func<bool,bool>? requestDial=null,TouchAssistant.Native.NativeOwnerLifetime? owner=null){
        this.report=report;this.openSettings=openSettings;this.requestDial=requestDial;this.owner=owner;client=new(".ManualNativeTest",lifetime.Token,owner);
    }
    private Guid centerToken;
    private readonly TouchAssistant.Native.CenterSubscriptionLifetime subscription=new();
    private Task? eventsTask;
    private readonly Core.AsyncWorkLifetime operations=new();
    private bool eventWaitFault;
    private readonly System.Threading.SemaphoreSlim mediaGate=new(1,1);
    private readonly System.Threading.SemaphoreSlim audioGate=new(1,1);
    public void CancelPending(){operations.Close();if(!lifetime.IsCancellationRequested)lifetime.Cancel();}
    private async Task WaitEventAsync(System.Threading.WaitHandle handle,System.Threading.CancellationToken cancellation){
        try{await Core.RegisteredOneShot.WaitAsync(handle,cancellation);}
        catch(Core.RegisteredOneShot.RetirementException){eventWaitFault=true;throw;}
    }
    public async Task StartEventsAsync(Action<Core.CenterState> changed){
        using var operation=operations.Enter();if(operation==null)return;
        if(eventsTask!=null||lifetime.IsCancellationRequested||subscription.Closing)return;
        try{
            // The bounded handshake has its own lifetime; close must be able
            // to retrieve the token even after canceling other client work.
            centerToken=await subscription.Begin(async ()=>{
                using var budget=new System.Threading.CancellationTokenSource(TimeSpan.FromSeconds(2));
                return await new TouchAssistant.Native.NativeSettingsClient(".ManualNativeTest",budget.Token,owner).SubscribeCenterAsync();
            });
            if(eventsTask!=null||lifetime.IsCancellationRequested||subscription.Closing||centerToken==Guid.Empty)return;
            var handle=System.Threading.EventWaitHandle.OpenExisting(TouchAssistant.Native.NativeSettingsClient.CenterEventName(centerToken));
            eventsTask=WatchEventsAsync(handle,changed);
        }catch(Exception error)when(TransportError(error)||error is System.Threading.WaitHandleCannotBeOpenedException){if(!lifetime.IsCancellationRequested)report(error.Message);}
    }
    private async Task WatchEventsAsync(System.Threading.EventWaitHandle handle,Action<Core.CenterState> changed){
        try{
            try{
                while(!lifetime.IsCancellationRequested){
                    await WaitEventAsync(handle,lifetime.Token);
                    if(lifetime.IsCancellationRequested)return;
                    var flags=await client.TakeCenterEventsAsync(centerToken);
                    if((flags&1)!=0)await RefreshAudioAsync();
                    if((flags&2)!=0){
                        await mediaGate.WaitAsync(lifetime.Token);
                        try{await RefreshMediaAsync();}finally{mediaGate.Release();}
                    }
                    if((flags&4)!=0)await RefreshSwitchesAsync();
                    if(!lifetime.IsCancellationRequested)changed(Core.CenterRefreshRouting.NativeEvents(flags));
                }
            }catch(Exception error)when(TransportError(error)){if(!lifetime.IsCancellationRequested&&!eventWaitFault){media=null;AudioState=null;report(error.Message);changed(Core.CenterState.Audio|Core.CenterState.Media);}}
        }finally{handle.Dispose();}
    }
    private async Task RefreshAudioAsync(){
        await audioGate.WaitAsync(lifetime.Token);
        try{AudioState=await client.AudioAsync();}catch(Exception e)when(TransportError(e)){AudioState=null;}
        finally{audioGate.Release();}
    }
    private async Task RefreshSwitchesAsync(){
        try{switches=await client.SystemSwitchesAsync();}catch(Exception e)when(TransportError(e)){switches=0;}
    }
    internal async Task<bool> ReleaseMediaOnCloseAsync(){
        CancelPending();
        bool watcherStopped=!eventWaitFault;
        if(eventsTask!=null){
            try{await eventsTask.WaitAsync(TimeSpan.FromMilliseconds(500));}
            catch(Exception error)when(error is TimeoutException or OperationCanceledException){watcherStopped=false;report("Center event wait release not confirmed.");}
        }
        try{await operations.Close().WaitAsync(TimeSpan.FromMilliseconds(500));}catch(TimeoutException){watcherStopped=false;report("Center command retirement not confirmed.");}
        watcherStopped&=!eventWaitFault;
        var released=await subscription.ReleaseAsync(async token=>{
            using var budget=new System.Threading.CancellationTokenSource(TimeSpan.FromSeconds(1));
            return await new TouchAssistant.Native.NativeSettingsClient(".ManualNativeTest",budget.Token,owner).UnsubscribeCenterAsync(token);
        },TimeSpan.FromSeconds(2));
        if(released){centerToken=Guid.Empty;media=null;}
        else report("Native center release not acknowledged; process-exit cleanup remains active.");
        report("Center close: subscription released="+released+"; event watcher stopped="+watcherStopped);
        if(!released||!watcherStopped)Core.RegisteredOneShot.RecordFault();
        return released&&watcherStopped;
    }
    public bool ActionsAvailable=>false;
    private readonly TouchAssistant.Native.NativeSettingsClient client;
    private byte dial,overlays,switches;
    public TouchAssistant.Native.NativeSettingsClient.AudioState? AudioState {get;private set;}
    private static bool? SwitchValue(int value)=>value==1?false:value==2?true:null;
    public int? Brightness {get;private set;}
    private TouchAssistant.Native.NativeSettingsClient.MediaSnapshot? media;
    public byte MediaCapabilities=>media?.Capabilities??0;
    public string MediaTitle=>media?.Title??string.Empty;
    private async Task RefreshMediaAsync(){
        if(centerToken==Guid.Empty||subscription.Closing||lifetime.IsCancellationRequested){media=null;return;}
        try{media=await client.MediaSnapshotAsync();}catch(Exception e)when(TransportError(e)){media=null;}
    }
    public async Task ExecuteMediaAsync(string operation){
        using var work=operations.Enter();if(work==null)return;
        var displayed=media;
        await mediaGate.WaitAsync(lifetime.Token);
        try{
        if(!ReferenceEquals(displayed,media)){report("Media state changed; select the updated player.");return;}
        var snapshot=media;media=null;
        if(snapshot==null||snapshot.Token==Guid.Empty)return;
        try{
            if(!await client.MediaCommandAsync(operation,snapshot.Token))report("Media session changed, expired, or command unavailable.");
        }catch(Exception e)when(TransportError(e)){report(e.Message);}
        if(!lifetime.IsCancellationRequested)await RefreshMediaAsync();
        }finally{mediaGate.Release();}
    }
    public bool? EnergySaver=>SwitchValue(switches&15);
    public bool? RotationLocked=>SwitchValue(switches>>4);
    public async Task RefreshSystemAsync(){
        using var work=operations.Enter();if(work==null)return;
        await RefreshAudioAsync();
        await RefreshSwitchesAsync();
        try{Brightness=await client.BrightnessAsync();}catch(Exception e)when(TransportError(e)){Brightness=null;}
        await mediaGate.WaitAsync(lifetime.Token);
        try{await RefreshMediaAsync();}finally{mediaGate.Release();}
    }
    public async Task SetBrightnessAsync(int level){
        using var work=operations.Enter();if(work==null)return;
        try{Brightness=await client.BrightnessAsync(level);if(Brightness==null)report("Native brightness unavailable.");}
        catch(Exception error)when(TransportError(error)){Brightness=null;report(error.Message);}
    }
    public async Task SetAudioAsync(int? level=null,bool? muted=null){
        using var work=operations.Enter();if(work==null)return;
        await audioGate.WaitAsync(lifetime.Token);
        try{
            AudioState=await client.AudioAsync(level,muted);
            if(AudioState==null)report("Native audio endpoint unavailable.");
        }catch(Exception e)when(TransportError(e)){AudioState=null;report(e.Message);}
        finally{audioGate.Release();}
    }
    public bool DialVisible=>(dial&2)!=0;
    public bool DialAvailable=>(dial&1)!=0;
    public bool? OverlayEnabled(int component)=>(overlays&(1<<component))==0?null:(overlays&(1<<(component+4)))!=0;
    private static bool TransportError(Exception e)=>e is System.IO.IOException or OperationCanceledException or UnauthorizedAccessException;
    public async Task RefreshRuntime(){
        using var work=operations.Enter();if(work==null)return;
        try{dial=await client.DialStateAsync();}catch(Exception e)when(TransportError(e)){dial=0;}
        try{overlays=await client.OverlayStateAsync();}catch(Exception e)when(TransportError(e)){overlays=0;}
    }
    public Task ToggleDialAsync(){
        // Reserve the explicit displayed intent before the first await. The center
        // close continuation owns the request after resource release is confirmed.
        if(lifetime.IsCancellationRequested||!DialAvailable||requestDial==null||!requestDial(!DialVisible))Unavailable();
        return Task.CompletedTask;
    }
    public async Task ToggleOverlayAsync(int component){
        using var work=operations.Enter();if(work==null)return;
        try{
            var snapshot=await client.ReadAsync();
            overlays=await client.OverlayStateAsync();
            var current=OverlayEnabled(component);
            if(!current.HasValue){Unavailable();return;}
            await client.SetOverlayEnabledAsync(component,!current.Value,snapshot.Revision);
            // The writer acknowledges disk commit first. Query the owner again;
            // never display an optimistic enabled flag as actual runtime state.
            overlays=await client.OverlayStateAsync();
            if(OverlayEnabled(component)!=!current.Value)
                report("Component configuration committed; runtime state not yet confirmed.");
        }catch(Exception error)when(TransportError(error)){overlays=0;report(error.Message);}
    }
    public Task Run(Func<Task> action){Unavailable();return Task.CompletedTask;}
    public void Run(Action action)=>Unavailable();
    public void ToggleTouchpad()=>Unavailable();
    public void ToggleTouchKeyboard()=>Unavailable();

    public void ToggleGamepad()=>Unavailable();
    public void ShowScanner()=>Unavailable();
    public void OpenSettings(string? feature=null){if(openSettings!=null&&!lifetime.IsCancellationRequested)openSettings(feature);else Unavailable();}
    public void FunctionState(string name,bool enabled,string glyph)=>Unavailable();
    public void Report(string message)=>report(message);
    private void Unavailable()=>report("Native control center actions are not connected in this visual acceptance build.");
}