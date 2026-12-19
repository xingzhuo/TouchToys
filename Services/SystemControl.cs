using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Management;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using System.Threading;
using TouchAssistant.Native;
using TouchAssistant.Core;
using static TouchAssistant.Core.CenterRefreshRouting;
using Windows.Devices.Radios;
using Windows.Media.Control;
using Windows.Networking.Connectivity;
using Windows.Networking.NetworkOperators;
using Windows.System.Power;

namespace TouchAssistant.Services;

internal sealed class SystemControl : IDisposable
{
#if DEBUG
    internal static Action<string>? DebugInitializeMemorySample {get;set;}
    internal int DebugFullSnapshotReads {get;private set;}
#endif
    public event Action<string>? Notice;
    public event Action? PlaybackChanged;
    public event Action<CenterState>? StateChanged;
#if DEBUG
    internal int DebugPlaybackSubscribers=>PlaybackChanged?.GetInvocationList().Length??0;
    internal int DebugStateSubscribers=>StateChanged?.GetInvocationList().Length??0;
#endif
    private volatile bool disposed;
    private static readonly Core.AsyncWorkLifetime hostWork=new();
    private readonly object subscriptions=new();
    private static int detachFault;
    internal static void RecordReleaseFailure(Exception error,string source){Interlocked.Exchange(ref detachFault,1);Diagnostics.Error(error,source);}
    private static void Detach(Action action){try{action();}catch(Exception error){RecordReleaseFailure(error,"SystemControl.Detach");}}
    private int active;
    private const int AudioChanged=1,OutputChanged=2,NetworkChanged=4,PowerChanged=8,BrightnessChanged=16,FullSnapshot=32,AudioRead=64,EnergyChanged=2048;
    private Microsoft.UI.Dispatching.DispatcherQueue? stateQueue;
    private AudioEndpointWatch? audioWatch;
    private ManagementEventWatcher? brightnessWatch;
    private readonly List<Action> stateDetach=new();
    private int pendingState,queuedState;
    private bool stateStarted;
    private void AttachState(Action attach,Action detach)
    {
        try{attach();stateDetach.Add(detach);}catch(Exception e){Diagnostics.Error(e,"SystemControl.StateSubscribe");}
    }
    private void QueueState(int flags)
    {
        if(!Active)return;
        Interlocked.Or(ref pendingState,flags);
        if(Interlocked.Exchange(ref queuedState,1)!=0)return;
        if(stateQueue?.TryEnqueue(async()=>await DrainStateAsync())!=true)Interlocked.Exchange(ref queuedState,0);
    }
    private async Task DrainStateAsync()
    {
        try{
            int flags=Interlocked.Exchange(ref pendingState,0);
            if(Active&&flags!=0)await refreshGate.Request(flags,RefreshPassAsync);
        }catch(Exception e){Diagnostics.Error(e,"SystemControl.StateEvent");}
        finally{
            Interlocked.Exchange(ref queuedState,0);
            if(Active&&Volatile.Read(ref pendingState)!=0)QueueState(0);
        }
    }
    private void RadioStateChanged(Radio sender,object args)=>QueueState(sender.Kind==RadioKind.WiFi?WifiChanged|HotspotRead:sender.Kind==RadioKind.Bluetooth?BluetoothChanged:NetworkChanged);
    private void NetworkStateChanged(object sender)=>QueueState(NetworkChanged);
    private void PowerStateChanged(object? sender,object args)=>QueueState(PowerChanged);
    private void EnergyStateChanged(object? sender,object args)=>QueueState(EnergyChanged);
    private int interactiveBrightnessWrite;
    internal void SetInteractiveBrightnessWrite(bool active)=>Volatile.Write(ref interactiveBrightnessWrite,active?1:0);
    private bool InteractiveBrightnessWrite=>Volatile.Read(ref interactiveBrightnessWrite)!=0;
    private void MonitorBrightnessChanged(object sender,EventArrivedEventArgs args){
        if(!InteractiveBrightnessWrite)QueueState(BrightnessChanged);
    }
    private async Task StartStateEventsAsync()
    {
        lock(subscriptions){
            if(!Active||stateStarted)return;stateStarted=true;
            stateQueue=Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread();
            if(stateQueue==null)return;
            AttachState(()=>NetworkInformation.NetworkStatusChanged+=NetworkStateChanged,()=>NetworkInformation.NetworkStatusChanged-=NetworkStateChanged);
            AttachState(()=>PowerManager.BatteryStatusChanged+=PowerStateChanged,()=>PowerManager.BatteryStatusChanged-=PowerStateChanged);
            AttachState(()=>PowerManager.PowerSupplyStatusChanged+=PowerStateChanged,()=>PowerManager.PowerSupplyStatusChanged-=PowerStateChanged);
            AttachState(()=>PowerManager.RemainingChargePercentChanged+=PowerStateChanged,()=>PowerManager.RemainingChargePercentChanged-=PowerStateChanged);
            AttachState(()=>PowerManager.EnergySaverStatusChanged+=EnergyStateChanged,()=>PowerManager.EnergySaverStatusChanged-=EnergyStateChanged);
#if DEBUG
            DebugInitializeMemorySample?.Invoke("service network and power events");
#endif
            try{audioWatch=new AudioEndpointWatch(rebind=>QueueState(rebind?OutputChanged:AudioChanged),()=>Interlocked.Read(ref audioWriteVersion));audioWatch.Start();}
            catch(Exception e){Diagnostics.Error(e,"Audio.EventSubscribe");audioWatch?.Dispose();audioWatch=null;}
        }
#if DEBUG
        DebugInitializeMemorySample?.Invoke("service audio notifications");
#endif
        // Extrinsic WMI event (not WITHIN / polling). Start away from UI;
        // unsupported providers retain opening/action snapshots, no retry timer.
        await Task.Run(()=>{
            ManagementEventWatcher? watcher=null;bool watcherStarted=false;
            try{
                if(!Active)return;
                watcher=new ManagementEventWatcher(@"root\wmi","SELECT * FROM WmiMonitorBrightnessEvent");
                watcher.EventArrived+=MonitorBrightnessChanged;
                watcher.Start();watcherStarted=true;
                lock(subscriptions){if(Active){brightnessWatch=watcher;watcher=null;}}
            }catch(Exception e){Diagnostics.Error(e,"Brightness.EventSubscribe");}
            finally{if(watcher!=null)ReleaseBrightnessWatch(watcher,watcherStarted);}
        });
    }
    private void ReleaseBrightnessWatch(ManagementEventWatcher watcher,bool started=true)
    {
        Detach(()=>watcher.EventArrived-=MonitorBrightnessChanged);
        if(started)Detach(watcher.Stop);Detach(watcher.Dispose);
    }
    private bool Active=>!disposed&&!hostWork.Closed;
    private bool CanAct=>Active&&InputDesktopState.CanInteract();
    private IDisposable? Enter(){lock(subscriptions){if(disposed)return null;var work=hostWork.Enter();if(work==null)return null;active++;return new InstanceWork(this,work);}}
    private sealed class InstanceWork(SystemControl owner,IDisposable host):IDisposable{private SystemControl? instance=owner;public void Dispose(){var current=Interlocked.Exchange(ref instance,null);if(current==null)return;lock(current.subscriptions)current.active--;host.Dispose();}}
    internal static void BeginHostExit()=>hostWork.Close();
    internal static async Task<bool> ConfirmHostExitAsync(){try{await hostWork.Close().WaitAsync(TimeSpan.FromSeconds(3));return Volatile.Read(ref detachFault)==0;}catch(TimeoutException){return false;}}
    private void Notify(string message){if(!disposed&&!hostWork.Closed)Notice?.Invoke(message);}
    private void PublishState(CenterState areas){if(areas!=CenterState.None&&!disposed&&!hostWork.Closed)StateChanged?.Invoke(areas);}
    private GlobalSystemMediaTransportControlsSession? currentSession;
    private volatile GlobalSystemMediaTransportControlsSessionManager? media;
    private readonly Core.CoalescedRefresh mediaRefreshGate=new();
    private long mediaRevision,mediaEventVersion;
    private volatile Radio[] radios = Array.Empty<Radio>();
    private volatile bool radioAccess;
    private DateTime brightnessChecked;private long audioWriteVersion,brightnessWriteVersion;private bool audioReadAfterWrite;
    private readonly Core.CoalescedRefresh refreshGate=new();
    public string MediaTitle { get; private set; } = "暂无媒体";
    private string MediaArtworkKey {get;set;}="";
    private Windows.Storage.Streams.IRandomAccessStreamReference? MediaArtwork {get;set;}
    internal (Windows.Storage.Streams.IRandomAccessStreamReference? Reference,string Key) ReadArtwork(){lock(subscriptions)return (MediaArtwork,MediaArtworkKey);}
    internal bool IsCurrentArtwork(string key){lock(subscriptions)return MediaArtworkKey==key;}
    public bool IsPlaying { get; private set; }
    public bool? Muted {get;private set;}
    public double Volume { get; private set; }
    public double? Brightness { get; private set; }
    public bool Wifi => radios.Any(r => r.Kind == RadioKind.WiFi && r.State == RadioState.On);
    public bool Bluetooth => radios.Any(r => r.Kind == RadioKind.Bluetooth && r.State == RadioState.On);
    public bool HasWifi => radios.Any(r => r.Kind == RadioKind.WiFi);
    public bool HasBluetooth => radios.Any(r => r.Kind == RadioKind.Bluetooth);
    public bool EnergySaver => PowerManager.EnergySaverStatus == EnergySaverStatus.On;
    public bool Hotspot { get; private set; }
    public bool? FlightMode { get; private set; }
    public async Task InitializeAsync(Action<Task>? openingSnapshot=null)
    {
        using var work=Enter();if(work==null)return;
        async Task Radios(){try{var access=await Radio.RequestAccessAsync();if(disposed||hostWork.Closed)return;var found=await Radio.GetRadiosAsync();lock(subscriptions){if(disposed||hostWork.Closed)return;radioAccess=access==RadioAccessStatus.Allowed;radios=found.ToArray();foreach(var radio in radios)AttachState(()=>radio.StateChanged+=RadioStateChanged,()=>radio.StateChanged-=RadioStateChanged);}PublishState(CenterState.Wifi|CenterState.Bluetooth);}catch(Exception e){Diagnostics.Error(e,"Radio.Initialize");}}
        async Task Media(){try{var manager=await GlobalSystemMediaTransportControlsSessionManager.RequestAsync();lock(subscriptions){if(disposed||hostWork.Closed)return;media=manager;media.CurrentSessionChanged+=MediaSessionChanged;media.SessionsChanged+=MediaSessionsChanged;}await RefreshMediaAsync();}catch(Exception e){Diagnostics.Error(e,"Media.Initialize");}}
#if DEBUG
        if(DebugInitializeMemorySample is {} sample){
            await StartStateEventsAsync();sample("service brightness watcher");
            await Radios();sample("service radio enumeration");
            await Media();sample("service media manager");
            var initial=RefreshAsync();openingSnapshot?.Invoke(initial);await initial;sample("service initial snapshots");
            return;
        }
#endif
        var eventTask=StartStateEventsAsync();var radioTask=Radios();var mediaTask=Media();
        var initialSnapshot=RefreshAsync();openingSnapshot?.Invoke(initialSnapshot);
        await Task.WhenAll(eventTask,radioTask,mediaTask,initialSnapshot);
    }
    private void MediaSessionChanged(GlobalSystemMediaTransportControlsSessionManager sender,CurrentSessionChangedEventArgs args)=>ManagerChanged(sender);
    private void MediaSessionsChanged(GlobalSystemMediaTransportControlsSessionManager sender,SessionsChangedEventArgs args)=>ManagerChanged(sender);
    private void ManagerChanged(GlobalSystemMediaTransportControlsSessionManager sender)
    {
        lock(subscriptions){if(!Active||!ReferenceEquals(sender,media))return;mediaEventVersion++;}
        _=RefreshMediaAsync(true);
    }
    private void OnMediaPropertiesChanged(GlobalSystemMediaTransportControlsSession sender,MediaPropertiesChangedEventArgs args)
    {
        lock(subscriptions){if(!Active||!ReferenceEquals(sender,currentSession))return;Interlocked.Increment(ref mediaRevision);mediaEventVersion++;}
        _=RefreshMediaAsync(true);
    }
    private void AttachSession(GlobalSystemMediaTransportControlsSession? session)
    {
        lock(subscriptions){
        if(session!=null&&(disposed||hostWork.Closed))return;
        if(ReferenceEquals(currentSession,session))return;
        if(currentSession is {} old){Detach(()=>old.PlaybackInfoChanged-=OnPlaybackChanged);Detach(()=>old.MediaPropertiesChanged-=OnMediaPropertiesChanged);}
        currentSession=session;Interlocked.Increment(ref mediaRevision);
        if(currentSession!=null){currentSession.PlaybackInfoChanged+=OnPlaybackChanged;currentSession.MediaPropertiesChanged+=OnMediaPropertiesChanged;}
        }
    }
    private void OnPlaybackChanged(GlobalSystemMediaTransportControlsSession sender, PlaybackInfoChangedEventArgs args)
    {
        using var work=Enter();if(work==null||!Active||!ReferenceEquals(sender,currentSession))return;
        long version;
        lock(subscriptions){if(!Active||!ReferenceEquals(sender,currentSession))return;version=++mediaEventVersion;}
        try{
            var playing=sender.GetPlaybackInfo()?.PlaybackStatus==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Playing;
            bool publish;
            lock(subscriptions){publish=Active&&version==mediaEventVersion&&ReferenceEquals(sender,currentSession);if(publish)IsPlaying=playing;}
            if(publish)PlaybackChanged?.Invoke();
        }catch(Exception e){Diagnostics.Error(e,"Media.Playback");}
        _=RefreshMediaAsync(true);
    }
    private static bool Playing(GlobalSystemMediaTransportControlsSession s)
    {try{return s.GetPlaybackInfo()?.PlaybackStatus==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Playing;}catch{return false;}}
    private Task RefreshMediaAsync(bool trailing=false)=>!Active||media==null?Task.CompletedTask:mediaRefreshGate.Request(1,RefreshMediaPassAsync,trailing);
    private async Task RefreshMediaPassAsync(int _)
    {
        using var work=Enter();if(work==null)return;
        long version;
        GlobalSystemMediaTransportControlsSessionManager? manager;
        lock(subscriptions){version=mediaEventVersion;manager=media;if(!Active||manager==null)return;}
        try {
            var preferred=manager.GetCurrentSession();var sessions=manager.GetSessions().ToList();
            if(preferred!=null&&!sessions.Contains(preferred))sessions.Insert(0,preferred);
            var candidates=sessions.OrderByDescending(s=>Playing(s)?(Equals(s,preferred)?3:2):Equals(s,preferred)?1:0).ToArray();
            GlobalSystemMediaTransportControlsSession? selected=null;
            GlobalSystemMediaTransportControlsSessionMediaProperties? properties=null;
            foreach(var candidate in candidates){
                try{
                    var value=await candidate.TryGetMediaPropertiesAsync();
                    lock(subscriptions){if(!Active||version!=mediaEventVersion)return;}
                    Diagnostics.State("Media.Session."+candidate.SourceAppUserModelId,$"Playing={Playing(candidate)}; HasTitle={!string.IsNullOrWhiteSpace(value.Title)}; HasArtwork={value.Thumbnail!=null}");
                    if(properties==null){selected=candidate;properties=value;}
                    if(!string.IsNullOrWhiteSpace(value.Title)){selected=candidate;properties=value;break;}
                }catch(Exception e){Diagnostics.Error(e,"Media.Properties."+candidate.SourceAppUserModelId);}
            }
            // Attach first, then read playback outside the shared lock. A callback
            // during either step invalidates this publication and queues a new pass.
            lock(subscriptions){
                if(!Active||version!=mediaEventVersion)return;
                AttachSession(selected);
                if(!Active||version!=mediaEventVersion)return;
            }
            bool playing=selected!=null&&Playing(selected);
            var source=selected?.SourceAppUserModelId;
            var thumbnail=properties?.Thumbnail;
            var title=properties?.Title;
            var artist=properties?.Artist;
            var album=properties?.AlbumTitle;
            Diagnostics.State("Media.Selection",$"Sessions={sessions.Count}; Selected={source??"none"}");
            lock(subscriptions){
                if(!Active||version!=mediaEventVersion)return;
                if(selected!=null&&properties!=null){
                    MediaArtwork=thumbnail;
                    MediaArtworkKey=source+"|"+title+"|"+artist+"|"+album+"|"+Interlocked.Read(ref mediaRevision);
                    MediaTitle=string.IsNullOrWhiteSpace(title)?Localization.T("正在播放媒体"):title;
                    if(!string.IsNullOrWhiteSpace(artist))MediaTitle+=" · "+artist;
                    IsPlaying=playing;
                }else{MediaArtwork=null;MediaArtworkKey="";MediaTitle=Localization.T("暂无媒体");IsPlaying=false;}
            }
        }catch(Exception error){lock(subscriptions){if(!Active||version!=mediaEventVersion)return;MediaArtwork=null;MediaArtworkKey="";MediaTitle=Localization.T("媒体暂不可用");IsPlaying=false;}Diagnostics.Error(error,"Media.Refresh");}
        PublishState(CenterState.Media);
    }
    public Task RefreshAsync()=>!Active?Task.CompletedTask:Task.WhenAll(refreshGate.Request(FullSnapshot,RefreshPassAsync),RefreshMediaAsync());
    internal Task RefreshBrightnessAsync()=>!Active?Task.CompletedTask:refreshGate.Request(BrightnessChanged,RefreshPassAsync);
    internal Task RefreshFeatureAsync(CenterState state){int flags=ActionReads(state);return !Active||flags==0?Task.CompletedTask:refreshGate.Request(flags,RefreshPassAsync);}
    // Opening/action snapshots and notification reads share one admission lane.
    // A notification that arrives during a snapshot requests only its affected flags.
    private async Task RefreshPassAsync(int flags)
    {
        using var work=Enter();if(work==null)return;
        bool full=(flags&FullSnapshot)!=0,audioChanged=false,flightChanged=false,hotspotChanged=false;
#if DEBUG
        if(full)DebugFullSnapshotReads++;
#endif
        if((flags&OutputChanged)!=0)audioWatch?.Rebind();
        void ApplyAudio(double level,bool? muted){audioChanged=Volume!=level||Muted!=muted;Volume=level;Muted=muted;}
        async Task Audio(){
            long version=Interlocked.Read(ref audioWriteVersion);
            var mailbox=audioWatch?.Notices;
            bool read=full||(flags&(OutputChanged|AudioRead))!=0;
            if((version&1)!=0){audioReadAfterWrite=true;mailbox?.DiscardAndStamp();return;}
            if(!read&&mailbox!=null){
                // A previous full read may already have consumed the notification.
                if(!mailbox.TryTake(out var notice,out long stamp))return;
                if(notice.CanUse(version)){
                    if(Active&&mailbox.Current(stamp)&&version==Interlocked.Read(ref audioWriteVersion)){ApplyAudio(notice.EffectiveLevel,notice.Muted);}
                    return;
                }
                // Malformed data or a write collision: use a fresh default-device read.
            }
            long revision=mailbox?.DiscardAndStamp()??0;
            bool Current()=>Active&&version==Interlocked.Read(ref audioWriteVersion)&&(mailbox==null||mailbox.Current(revision));
            try{var levels=await Task.Run(()=>Active?AudioEndpoint.ReadLevels():(0d,(bool?)null));if(!Current())return;ApplyAudio(levels.Item1,levels.Item2);if(full)PublishState(CenterState.Audio);}
            catch(Exception e){if(Current()){audioChanged=Muted.HasValue;Muted=null;}Diagnostics.Error(e,"Audio.Read");}
        }
        async Task BrightnessState(){
            if(InteractiveBrightnessWrite)return;
            if((flags&BrightnessChanged)!=0||Brightness.HasValue||(DateTime.UtcNow-brightnessChecked).TotalSeconds>15){
                long version=Interlocked.Read(ref brightnessWriteVersion);
                var read=await Task.Run(()=>Active&&!InteractiveBrightnessWrite?(Read:true,Value:ReadBrightness()):(Read:false,Value:(double?)null));
                if(!read.Read||!Active||InteractiveBrightnessWrite||version!=Interlocked.Read(ref brightnessWriteVersion))return;
                Brightness=read.Value;brightnessChecked=DateTime.UtcNow;if(full)PublishState(CenterState.Brightness);
            }
        }
        async Task Flight(){var value=await Task.Run(()=>Active?AirplaneMode.Read():null);if(!Active)return;flightChanged=FlightMode!=value;FlightMode=value;if(full)PublishState(CenterState.Flight);}
        async Task HotspotState(){try{var value=await Task.Run(()=>Active&&Tethering()?.TetheringOperationalState==TetheringOperationalState.On);if(!Active)return;hotspotChanged=Hotspot!=value;Hotspot=value;if(full)PublishState(CenterState.Hotspot);}catch{}}
        bool network=full||(flags&NetworkChanged)!=0;
        await Task.WhenAll(full||(flags&(AudioChanged|OutputChanged|AudioRead))!=0?Audio():Task.CompletedTask,
            full||(flags&BrightnessChanged)!=0?BrightnessState():Task.CompletedTask,
            network||(flags&FlightRead)!=0?Flight():Task.CompletedTask,network||(flags&HotspotRead)!=0?HotspotState():Task.CompletedTask);
        var areas=CenterState.None;
        if(audioChanged||(flags&OutputChanged)!=0)areas|=CenterState.Audio;
        if((flags&BrightnessChanged)!=0)areas|=CenterState.Brightness;
        if(!full&&flightChanged)areas|=CenterState.Flight;
        if(!full&&hotspotChanged)areas|=CenterState.Hotspot;
        if(network||(flags&WifiChanged)!=0)areas|=CenterState.Wifi;
        if(full||(flags&BluetoothChanged)!=0)areas|=CenterState.Bluetooth;
        if(full||(flags&PowerChanged)!=0)areas|=CenterState.Power;
        if(full||(flags&EnergyChanged)!=0)areas|=CenterState.Energy;
        PublishState(areas);
    }
    public async Task ToggleFlightAsync()
    {
        using var work=Enter();if(work==null)return;
        if (!await Task.Run(()=>CanAct&&AirplaneMode.Toggle()))
        {
            Notify(Localization.T("此 Windows 版本或设备不允许直接切换飞行模式，已打开系统设置。"));
            if(CanAct)Launch("ms-settings:network-airplanemode");
        }
    }
    public async Task<bool> MediaAsync(string operation)
    {
        using var work=Enter();if(work==null||!CanAct)return false;
        try
        {
            var session = currentSession??media?.GetCurrentSession();if(!CanAct)return false;
            if (session == null) { SendKeys(new[] { operation == "Previous" ? 0xB1 : operation == "Next" ? 0xB0 : 0xB3 }); return true; }
            bool done = operation switch { "Previous" => await session.TrySkipPreviousAsync(), "Next" => await session.TrySkipNextAsync(), _ => await session.TryTogglePlayPauseAsync() };
            if (!done) Notify(Localization.T("当前媒体应用不支持此控制。"));
            return done;
        }
        catch (Exception e) { Diagnostics.Error(e,"SystemControl");Notify(Localization.T("媒体控制失败：") + e.Message); }
        return false;
    }
    public async Task ToggleRadioAsync(RadioKind kind)
    {
        using var work=Enter();if(work==null)return;
        var radio = radios.FirstOrDefault(x => x.Kind == kind);
        try
        {
            if (CanAct && radio != null && radioAccess && await radio.SetStateAsync(radio.State == RadioState.On ? RadioState.Off : RadioState.On) == RadioAccessStatus.Allowed) return;
        }
        catch { }
        Notify(Localization.T(kind == RadioKind.WiFi ? "此设备需要在系统设置中切换 Wi-Fi。" : "此设备需要在系统设置中切换蓝牙。"));
        if(CanAct)Launch(kind == RadioKind.WiFi ? "ms-settings:network-wifi" : "ms-settings:bluetooth");
    }
    private static NetworkOperatorTetheringManager? Tethering()
    {
        var profile = NetworkInformation.GetInternetConnectionProfile();
        if (profile == null) return null;
        return NetworkOperatorTetheringManager.CreateFromConnectionProfile(profile);
    }
    public async Task ToggleHotspotAsync()
    {
        using var work=Enter();if(work==null)return;
        try
        {
            var manager = Tethering();
            if (manager != null&&CanAct)
            {
                var result = manager.TetheringOperationalState == TetheringOperationalState.On ? await manager.StopTetheringAsync() : await manager.StartTetheringAsync();
                if (result.Status == TetheringOperationStatus.Success) return;
            }
        }
        catch { }
        Notify(Localization.T("此设备需要在系统设置中切换移动热点。")); if(CanAct)Launch("ms-settings:network-mobilehotspot");
    }
    private void FinishAudioWrite(){
        Interlocked.Increment(ref audioWriteVersion);
        if(audioReadAfterWrite){audioReadAfterWrite=false;QueueState(AudioRead);}
    }
    private bool PublishAudioWrite((double Level,bool? Muted) levels,Core.AudioNoticeMailbox? mailbox,long binding){
        if(!Active)return false;
        if(mailbox!=null&&mailbox.Binding!=binding){QueueState(AudioRead);return true;}
        Volume=levels.Level;Muted=levels.Muted;PublishState(CenterState.Audio);return true;
    }
    public void ToggleMute(){
        using var work=Enter();if(work==null||!CanAct)return;
        var mailbox=audioWatch?.Notices;long binding=mailbox?.Binding??0;
        Interlocked.Increment(ref audioWriteVersion);
        try{PublishAudioWrite(AudioEndpoint.ToggleMuteAndRead(),mailbox,binding);}
        catch(Exception e){Diagnostics.Error(e,"SystemControl");QueueState(AudioRead);
            Notify(Localization.T("无法切换静音：") + e.Message);
        }finally{FinishAudioWrite();}
    }
    public async Task<bool> SetVolumeAsync(int value)
    {
        using var work=Enter();if(work==null||!CanAct)return false;
        var mailbox=audioWatch?.Notices;long binding=mailbox?.Binding??0;
        Interlocked.Increment(ref audioWriteVersion);
        try{
            var levels=await Task.Run<(double? Level,bool? Muted)>(()=>{
                if(!CanAct)return (null,null);
                var actual=AudioEndpoint.WriteAndRead(Math.Clamp(value,0,100)/100f,()=>CanAct);return (actual.Item1,actual.Item2);
            });
            if(!Active||!levels.Item1.HasValue)return false;
            return PublishAudioWrite((levels.Item1.Value,levels.Item2),mailbox,binding);
        }
        catch (Exception e) { Diagnostics.Error(e,"SystemControl");QueueState(AudioRead);Notify(Localization.T("无法调整音量：") + e.Message); return false; }
        finally{FinishAudioWrite();}
    }
    private static double? ReadBrightness()
    {
        try
        {
            using var query = new ManagementObjectSearcher("root\\WMI", "SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=True");
            using var results = query.Get();
            foreach (ManagementObject item in results) { using (item) return Convert.ToDouble(item["CurrentBrightness"]); }
        }
        catch { }
        return MonitorBrightness.Read();
    }
    // Cache only the sole successful internal-display target during a drag.
    // Reopen by object path on the worker; retain no WMI/COM handles between writes.
    private sealed record BrightnessTarget(string Path,long ExpiresAt);
    private BrightnessTarget? brightnessTarget;
    private static bool WriteWmiBrightness(ManagementObject item,byte level)
    {
        using var args=item.GetMethodParameters("WmiSetBrightness");
        args["Timeout"]=0u;args["Brightness"]=level;
        using var result=item.InvokeMethod("WmiSetBrightness",args,null);
        return result!=null&&Convert.ToUInt32(result["ReturnValue"])==0;
    }
    public async Task<bool> SetBrightnessAsync(double value,bool reuseWmiTarget=false)
    {
        using var work=Enter();if(work==null)return false;
        byte level=(byte)Math.Clamp(Math.Round(value),0,100);
        Interlocked.Increment(ref brightnessWriteVersion);
        try{
        bool success = await Task.Run(() =>
        {
            if(!CanAct)return false;

            try
            {
                var previousTarget=Interlocked.Exchange(ref brightnessTarget,null);
                var cached=reuseWmiTarget?previousTarget:null;
                if(cached!=null&&Environment.TickCount64<=cached.ExpiresAt){
                    try{
                        using var target=new ManagementObject(cached.Path);
                        if(CanAct&&WriteWmiBrightness(target,level)){
                            Volatile.Write(ref brightnessTarget,new BrightnessTarget(cached.Path,Environment.TickCount64+350));
                            return true;
                        }
                    }catch(ManagementException){ }
                }
                using var query = new ManagementObjectSearcher("root\\WMI", "SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=True"); using var results = query.Get();
                bool found = false;
                int count=0;string? successfulPath=null;
                foreach(ManagementObject item in results){
                    using(item){
                        count++;if(!CanAct)return false;
                        if(WriteWmiBrightness(item,level)){
                            found=true;
                            if(reuseWmiTarget)successfulPath=item.Path.Path;
                        }else Diagnostics.State("Brightness.WMI","Provider rejected brightness write");
                    }
                }
                if(reuseWmiTarget&&count==1&&!string.IsNullOrWhiteSpace(successfulPath))
                    Volatile.Write(ref brightnessTarget,new BrightnessTarget(successfulPath,Environment.TickCount64+350));
                return found || MonitorBrightness.Write(level,()=>CanAct);
            }
            catch(Exception error) { Diagnostics.Error(error,"Brightness.WMI");return CanAct&&MonitorBrightness.Write(level,()=>CanAct); }
        });
        if (!Active)return false;
        if (success) Brightness = level;
        return success;
        }finally{Interlocked.Increment(ref brightnessWriteVersion);}
    }
    public async Task KeysAsync(IReadOnlyList<int> keys, CancellationToken cancellation = default)
    {
        using var work=Enter();if(work==null)return;
        cancellation.ThrowIfCancellationRequested();if(!CanAct)return;
        if (keys.Contains(0x100)) await SetBrightnessAsync((Brightness ?? ReadBrightness() ?? 50) + 10);
        if (keys.Contains(0x101)) await SetBrightnessAsync((Brightness ?? ReadBrightness() ?? 50) - 10);
        cancellation.ThrowIfCancellationRequested(); if(!CanAct)return;var chord=keys.Where(x => x > 0 && (x < 256 || x is >=0x201 and <=0x205)).ToArray();if(chord.Length!=0)await KeyboardInput.ShortcutAsync(chord);
    }
    public static void SendKeys(IReadOnlyList<int> keys)=>KeyboardInput.Tap(keys);
    internal static System.Threading.Tasks.Task SendHotkeyAsync(IReadOnlyList<int> keys,int holdMs=45)=>KeyboardInput.TapAsync(keys,holdMs);
    internal static void SetKeysHeld(IReadOnlyList<int> keys,bool down)=>KeyboardInput.Held(keys,down);
    public static void Launch(string target)
    {
        using var work=hostWork.Enter();if(work==null||hostWork.Closed||!InputDesktopState.CanInteract())return;
        target = target.Trim(); if (target.Length == 0) return;
        if (target.StartsWith("shell:AppsFolder\\", StringComparison.OrdinalIgnoreCase)){using var launched=Process.Start(new ProcessStartInfo("explorer.exe") { Arguments = target, UseShellExecute = true });}
        else if (target.Contains('!') && !System.IO.File.Exists(target)){using var launched=Process.Start(new ProcessStartInfo("explorer.exe") { Arguments = "shell:AppsFolder\\" + target, UseShellExecute = true });}
        else {
                try{using var launched=Process.Start(new ProcessStartInfo(target) { UseShellExecute = true });}
                catch(System.ComponentModel.Win32Exception error) when(target.StartsWith("ms-settings:",StringComparison.OrdinalIgnoreCase)){
                    Diagnostics.Error(error,"Settings.ShellActivation");_=LaunchSettingsFallback(target);
                }
            }
    }
    private static async Task LaunchSettingsFallback(string target)
    {
        using var work=hostWork.Enter();if(work==null||hostWork.Closed||!InputDesktopState.CanInteract())return;
        try{if(!await Windows.System.Launcher.LaunchUriAsync(new Uri(target)))throw new InvalidOperationException(Localization.T("系统设置未接受打开请求。"));}
        catch(Exception error){Diagnostics.Error(error,"Settings.UriActivation");if(!hostWork.Closed)App.CurrentApp.Report(Localization.T("系统设置暂时无法打开，请从 Windows 设置中进入。"));}
    }
    public static void LaunchRecorder() => Launch("shell:AppsFolder\\Microsoft.WindowsSoundRecorder_8wekyb3d8bbwe!App");
    public bool TryDisposeIdle(){lock(subscriptions){if(active!=0)return false;Dispose();return true;}}
    public void Dispose() {
        lock(subscriptions){if(disposed)return;disposed=true;
            if(media is {} manager){Detach(()=>manager.CurrentSessionChanged-=MediaSessionChanged);Detach(()=>manager.SessionsChanged-=MediaSessionsChanged);}
            foreach(var detach in stateDetach)Detach(detach);stateDetach.Clear();
            if(audioWatch is {} audio){audioWatch=null;Detach(audio.Dispose);}
            if(brightnessWatch is {} watcher){brightnessWatch=null;ReleaseBrightnessWatch(watcher);}
            Interlocked.Exchange(ref pendingState,0);stateQueue=null;
            AttachSession(null);radios=Array.Empty<Radio>();media=null;MediaArtwork=null;MediaArtworkKey="";
        }
        Notice=null;PlaybackChanged=null;StateChanged=null;
    }
}

[ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")] internal class MMDeviceEnumerator { }
[ComImport, Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
internal interface IMMDeviceEnumerator
{
    [PreserveSig] int EnumAudioEndpoints(int flow, uint mask, out nint devices);
    [PreserveSig] int GetDefaultAudioEndpoint(int flow, int role, out IMMDevice device);
    [PreserveSig] int GetDevice([MarshalAs(UnmanagedType.LPWStr)] string id,out IMMDevice device);
    [PreserveSig] int RegisterEndpointNotificationCallback(nint callback);
    [PreserveSig] int UnregisterEndpointNotificationCallback(nint callback);
}
[ComImport, Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
internal interface IMMDevice { [PreserveSig] int Activate(ref Guid id, uint context, nint parameters, [MarshalAs(UnmanagedType.IUnknown)] out object instance); [PreserveSig] int OpenPropertyStore(uint access,out nint properties); [PreserveSig] int GetId([MarshalAs(UnmanagedType.LPWStr)] out string id); }
[ComImport, Guid("5CDF2C82-841E-4546-9722-0CF74078229A"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
internal interface IAudioEndpointVolume
{
    [PreserveSig] int RegisterControlChangeNotify(nint notify); [PreserveSig] int UnregisterControlChangeNotify(nint notify); [PreserveSig] int GetChannelCount(out uint count);
    [PreserveSig] int SetMasterVolumeLevel(float level, ref Guid context); [PreserveSig] int SetMasterVolumeLevelScalar(float level, ref Guid context);
    [PreserveSig] int GetMasterVolumeLevel(out float level); [PreserveSig] int GetMasterVolumeLevelScalar(out float level);
    [PreserveSig] int SetChannelVolumeLevel(uint channel, float level, ref Guid context); [PreserveSig] int SetChannelVolumeLevelScalar(uint channel, float level, ref Guid context);
    [PreserveSig] int GetChannelVolumeLevel(uint channel, out float level); [PreserveSig] int GetChannelVolumeLevelScalar(uint channel, out float level);
    [PreserveSig] int SetMute([MarshalAs(UnmanagedType.Bool)] bool mute, ref Guid context); [PreserveSig] int GetMute([MarshalAs(UnmanagedType.Bool)] out bool mute);
}
internal static class AudioEndpoint
{
    private static T Use<T>(Func<IAudioEndpointVolume, T> action)=>WithDevice((_,volume)=>action(volume));
    private static void Release(object? value){if(value==null)return;try{Marshal.ReleaseComObject(value);}catch(Exception error){SystemControl.RecordReleaseFailure(error,"AudioEndpoint.Release");}}
    internal readonly record struct Snapshot(string Device,float Level,bool Muted);
    private static T WithDevice<T>(Func<IMMDevice,IAudioEndpointVolume,T> action)
    {
        var enumerator=(IMMDeviceEnumerator)new MMDeviceEnumerator();IMMDevice? device=null;object? endpoint=null;
        try{Marshal.ThrowExceptionForHR(enumerator.GetDefaultAudioEndpoint(0,0,out device));var id=typeof(IAudioEndpointVolume).GUID;Marshal.ThrowExceptionForHR(device.Activate(ref id,23,0,out endpoint));return action(device,(IAudioEndpointVolume)endpoint);}
        finally{Release(endpoint);Release(device);Release(enumerator);}
    }
    internal static Snapshot Capture()=>WithDevice((device,volume)=>{Marshal.ThrowExceptionForHR(device.GetId(out string id));Marshal.ThrowExceptionForHR(volume.GetMasterVolumeLevelScalar(out float level));Marshal.ThrowExceptionForHR(volume.GetMute(out bool muted));return new Snapshot(id,level,muted);});
    internal static bool Restore(Snapshot snapshot)=>WithDevice((device,volume)=>{Marshal.ThrowExceptionForHR(device.GetId(out string id));if(id!=snapshot.Device)return false;var context=Guid.Empty;Marshal.ThrowExceptionForHR(volume.SetMasterVolumeLevelScalar(snapshot.Level,ref context));Marshal.ThrowExceptionForHR(volume.SetMute(snapshot.Muted,ref context));Marshal.ThrowExceptionForHR(volume.GetMasterVolumeLevelScalar(out float actual));Marshal.ThrowExceptionForHR(volume.GetMute(out bool muted));return Math.Abs(actual-snapshot.Level)<=0.005f&&muted==snapshot.Muted;});
    internal static (double,bool?) ToggleMuteAndRead()=>Use(e=>{
        var id=Core.AudioNoticeMailbox.LocalWriteContext;Marshal.ThrowExceptionForHR(e.GetMute(out bool mute));Marshal.ThrowExceptionForHR(e.SetMute(!mute,ref id));return ReadLevels(e);
    });
    public static void Adjust(double percent)=>Use(e=>{Marshal.ThrowExceptionForHR(e.GetMasterVolumeLevelScalar(out float current));Marshal.ThrowExceptionForHR(e.GetMute(out bool muted));float next=(float)Math.Clamp((muted?0:current)+percent/100,0,1);var id=Guid.Empty;Marshal.ThrowExceptionForHR(e.SetMasterVolumeLevelScalar(next,ref id));if(next>0)Marshal.ThrowExceptionForHR(e.SetMute(false,ref id));return 0;});
    private static (double,bool?) ReadLevels(IAudioEndpointVolume e){Marshal.ThrowExceptionForHR(e.GetMasterVolumeLevelScalar(out float v));Marshal.ThrowExceptionForHR(e.GetMute(out bool mute));return (mute?0d:v*100d,mute);}
    internal static (double,bool?) ReadLevels()=>Use<(double,bool?)>(ReadLevels);
    public static double Read()=>ReadLevels().Item1;
    internal static (double,bool?) WriteAndRead(float value,Func<bool> current)=>Use(e=>{var id=Core.AudioNoticeMailbox.LocalWriteContext;if(!current())throw new OperationCanceledException();Marshal.ThrowExceptionForHR(e.SetMasterVolumeLevelScalar(value,ref id));Marshal.ThrowExceptionForHR(e.GetMute(out bool muted));if(!current())throw new OperationCanceledException();if(muted!=(value==0))Marshal.ThrowExceptionForHR(e.SetMute(value==0,ref id));return ReadLevels(e);});
}
