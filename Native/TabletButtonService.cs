using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.UI.Dispatching;
using TouchAssistant.Models;
using TouchAssistant.Services;
namespace TouchAssistant.Native;
internal sealed class TabletButtonService : IDisposable
{
    internal sealed record VolumeCandidate(string Id,string Name,string Status,string Chain,string Model="");
    readonly SettingsStore store;readonly DispatcherQueue queue;readonly OverlayTimer timer;
    readonly Core.TabletButtonGestures gestures=new();CancellationTokenSource? readerCancel;Task? readerTask;
    private readonly Core.AsyncWorkLifetime operations=new();
    private readonly Core.TabletReaderRetryGate retry=new();
    internal bool ManualRetryRequired=>retry.Failure!=null;
    internal const string ManualRetryNotice="\u673a\u8eab\u6309\u952e\u8fde\u63a5\u5931\u8d25\uff0c\u8bf7\u5728\u8bbe\u7f6e\u4e2d\u70b9\u51fb\u91cd\u65b0\u8fde\u63a5\u3002";
    private bool volumeReleaseUnconfirmed,audioReleaseUnconfirmed;
    private volatile bool readerReleaseUnconfirmed;
    TabletVolumeLease? lease;bool disposed,adapting,changingMode;int mask,seen;long powerSince;bool powerTimedOut,powerSequence;
    string stamp="";int readerGeneration;long statusReadAt;
    internal bool ScanCompleted {get;private set;}
    private int verificationGeneration;private TaskCompletionSource<bool>? verificationDone;internal bool InputSelected {get;private set;}
    internal void SelectInput(string path){if(disposed||exitDraining||!Inputs.Contains(path)||Busy&&!Verifying)return;CancelVerification();seen=0;InputSelected=true;store.Value.TabletButtons.InputPath=path;int generation=readerGeneration;store.Save();if(generation==readerGeneration)RestartReader(manual:true);SetStatus("已选择设备，请等待连接后点击验证按键；无反应时可更换选项");}
    internal bool Verifying {get;private set;}
    internal string VerificationPrompt=>Localization.T((seen&1)==0?"请短按并松开电源键（先将系统电源按键设为不执行任何操作）":(seen&2)==0?"请短按并松开音量+键":(seen&4)==0?"请短按并松开音量-键":"三个按键已收到输入");
    internal int SeenButtons=>((seen&1)!=0?1:0)+((seen&2)!=0?1:0)+((seen&4)!=0?1:0);
    internal bool NeedsElevation {get;private set;}
    internal bool Connected {get;private set;}internal bool Busy=>adapting||changingMode;
    internal double Progress {get;private set;}internal string Status {get;private set;}="未连接";
    internal string SuppressionStatus {get;private set;}="";
    internal bool SavedVolumeSuppressionPending=>lease==null&&store.Value.TabletButtons.VolumeMode is "Block" or "Power";
    internal bool CanEnableSavedVolumeSuppression=>SavedVolumeSuppressionPending&&Connected&&!Busy&&!TabletRuntime.InputPaused&&!string.IsNullOrEmpty(store.Value.TabletButtons.VolumeDevice);
    internal string[] Inputs {get;private set;}=Array.Empty<string>();internal VolumeCandidate[] Volumes {get;private set;}=Array.Empty<VolumeCandidate>();
    internal event Action? Changed;
    internal TabletButtonService(SettingsStore settings){store=settings;queue=DispatcherQueue.GetForCurrentThread();timer=new OverlayTimer(queue);timer.Interval=TimeSpan.FromMilliseconds(35);timer.Tick+=(_,_)=>Tick();store.Changed+=SettingsChanged;TabletRuntime.Changed+=PostureChanged;RestartReader();}
    void SetStatus(string text,double progress=-1){Status=Localization.T(text);if(progress>=0)Progress=progress;Changed?.Invoke();Diagnostics.State("TabletButtons",$"Connected={Connected}; Mask={mask}; Status={Status}; Mode={store.Value.TabletButtons.VolumeMode}; Suppression={SuppressionStatus}");}
    void PostureChanged(){
        if(disposed||exitDraining)return;
        RestartReader();

    }
    void SettingsChanged(){if(disposed||exitDraining)return;string next=store.Value.TabletButtons.InputPath;if(next!=stamp)RestartReader(manual:true);if(store.Value.TabletButtons.VolumeMode is "None" or "Restore")lease?.Update(false);RefreshTimer();}
    // The reader posts the actual HID edges. Keep a timer only while a delayed
    // click, suppression heartbeat, or explicit audio-restore sampling needs it.
    void RefreshTimer(){
        if(disposed||exitDraining)return;
        bool needed=Core.TabletButtonGestures.NeedsTimer(Connected,TabletRuntime.InputPaused,gestures.HasPendingFlush,lease!=null,store.Value.TabletButtons.VolumeMode=="Restore");
        if(needed&&!timer.IsRunning)timer.Start();
        else if(!needed&&timer.IsRunning)timer.Stop();
    }
    void RestartReader(bool manual=false){if(disposed||exitDraining)return;bool allowed=retry.TryBegin(manual,TabletRuntime.InputPaused);powerSequence=false;powerSince=0;stamp=store.Value.TabletButtons.InputPath;var prior=readerTask;var retired=readerCancel;readerCancel=null;
        if(retired!=null){
            retired.Cancel();
            if(prior==null)retired.Dispose();
            else _=prior.ContinueWith(_=>retired.Dispose(),CancellationToken.None,TaskContinuationOptions.ExecuteSynchronously,TaskScheduler.Default);
        }
        int generation=++readerGeneration;Connected=false;if(lease==null)timer.Stop();mask=0;powerSequence=false;gestures.Reset();
        lease?.Update(false);
        if(TabletRuntime.InputPaused){if(Verifying)CancelVerification();SetStatus("Paused by tablet mode");return;}
        if(!allowed){SetStatus(retry.Failure!);return;}
        readerCancel=new();var token=readerCancel.Token;
        gestures.Update(0,Environment.TickCount64);SetStatus("正在连接机身按键");string preferred=stamp;
        readerTask=Task.Run(async()=>{
            // A canceled FileStream ReadAsync must actually finish before a
            // new reader can open a HID device.
            if(prior!=null){try{await prior.ConfigureAwait(false);}catch(OperationCanceledException){}catch(Exception error){readerReleaseUnconfirmed=true;Diagnostics.Error(error,"TabletButtons.ReaderDrain");}}
            string? failure=null;bool elevation=false;
            try{
                if(token.IsCancellationRequested)return;
                var paths=TabletHid.Scan(out bool complete);
                string? path=string.IsNullOrEmpty(preferred)?(paths.Length==1?paths[0]:null):paths.FirstOrDefault(p=>string.Equals(p,preferred,StringComparison.OrdinalIgnoreCase));
                if(token.IsCancellationRequested)return;
                if(path==null)failure=!complete?ManualRetryNotice:paths.Length>1?"\u68c0\u6d4b\u5230\u591a\u4e2a\u8f93\u5165\u8bbe\u5907\uff0c\u8bf7\u9009\u62e9\u540e\u8fde\u63a5":"\u672a\u627e\u5230\u517c\u5bb9\u7684\u673a\u8eab\u6309\u952e\u8bbe\u5907";
                else {
                    await TabletHid.Read(path,()=>queue.TryEnqueue(()=>{if(generation!=readerGeneration||disposed||exitDraining)return;Connected=true;NeedsElevation=false;RefreshTimer();SetStatus(ScanCompleted?"\u5df2\u8fde\u63a5\uff0c\u8bf7\u70b9\u51fb\u9a8c\u8bc1\u6309\u952e\uff0c\u4f9d\u6b21\u77ed\u6309\u7535\u6e90\u3001\u97f3\u91cf+\u3001\u97f3\u91cf-":"\u673a\u8eab\u6309\u952e\u5df2\u8fde\u63a5");}),value=>{long tick=Environment.TickCount64;queue.TryEnqueue(()=>{if(generation==readerGeneration&&!disposed&&!exitDraining)OnReport(value,tick);});},token);
                    failure=ManualRetryNotice;
                }
            }catch(OperationCanceledException) when(token.IsCancellationRequested){return;}
            catch(Exception error){Diagnostics.Error(error,"TabletButtons.Read");elevation=error is System.ComponentModel.Win32Exception w&&w.NativeErrorCode==5;failure=elevation?"\u673a\u8eab\u6309\u952e\u8bbf\u95ee\u88ab\u62d2\u7edd\uff0c\u8bf7\u4ee5\u7ba1\u7406\u5458\u6743\u9650\u91cd\u65b0\u8fde\u63a5":"\u673a\u8eab\u6309\u952e\u8bfb\u53d6\u5931\u8d25\uff0c\u8bf7\u91cd\u65b0\u9002\u914d\u5e76\u5bfc\u51fa\u8bca\u65ad\u8bb0\u5f55";}
            if(token.IsCancellationRequested)return;
            queue.TryEnqueue(()=>{
                if(generation!=readerGeneration||disposed||exitDraining)return;
                retry.Fail(failure??ManualRetryNotice);NeedsElevation=elevation;
                Connected=false;mask=0;gestures.Reset();gestures.Update(0,Environment.TickCount64);lease?.Update(false);RefreshTimer();
                if(Verifying)CancelVerification();
                SetStatus(retry.Failure!);
                // Report chassis connection failure only in the settings status and diagnostics, not a floating hint.
            });
        });
    }
    void OnReport(int value,long tick){
        if(DesktopVisibility.Locked||TabletRuntime.InputPaused||!InputDesktopState.CanInteract()){mask=0;gestures.Reset();lease?.Update(false);RefreshTimer();return;}
        int prior=mask;mask=value;seen|=value;if(Verifying&&seen==7)verificationDone?.TrySetResult(true);
        if((mask&1)!=0&&(prior&1)==0){powerSince=tick;powerTimedOut=false;powerSequence=true;}if(mask==0){powerTimedOut=false;powerSequence=false;}
        if(store.Value.TabletButtons.VolumeMode=="Restore")TrackAudio(prior,mask);
        foreach(int gesture in gestures.Update(mask,tick))Emit(gesture);
        UpdateLease();RefreshTimer();if(adapting)Progress=80+SeenButtons*6; if(adapting||prior!=mask)Changed?.Invoke();
    }
    void Emit(int index){if(adapting||disposed||exitDraining||DesktopVisibility.Locked||TabletRuntime.InputPaused||!InputDesktopState.CanInteract())return;if(store.Value.TabletButtons.Actions.TryGetValue(index.ToString(),out var action)&&action.Enabled&&action.Kind!=ActionKind.None)App.CurrentApp.BeginPhysicalKey(action);}
    void Tick(){if(disposed||exitDraining)return;if(TabletRuntime.InputPaused){UpdateLease();RefreshTimer();return;}foreach(int gesture in gestures.Flush(Environment.TickCount64))Emit(gesture);UpdateLease();SampleAudio();RefreshTimer();}
    void UpdateLease(){if(lease==null)return;if(changingMode){lease.Update(false);return;}bool secure=DesktopVisibility.Locked||TabletRuntime.InputPaused||!Connected;if(Environment.TickCount64-powerSince>=10000&&mask!=0)powerTimedOut=true;
        bool block=!secure&&(store.Value.TabletButtons.VolumeMode=="Block"||(store.Value.TabletButtons.VolumeMode=="Power"&&!powerTimedOut&&(mask&1)!=0));
        // Keep a power chord paused until every chassis button is released.
        if(!secure&&store.Value.TabletButtons.VolumeMode=="Power"&&!powerTimedOut&&mask!=0&&powerSequence&&Environment.TickCount64-powerSince<10000)block=true;
        lease.Update(block);
        if(Environment.TickCount64-statusReadAt<250)return;statusReadAt=Environment.TickCount64;string state=lease.ReadStatus();if(state!=SuppressionStatus){SuppressionStatus=state;Changed?.Invoke();}
    }
    private Task<VolumeCandidate[]>? volumeScan;
    private Task<VolumeCandidate[]> ScanVolumeDevices()
    {
        if(volumeScan==null||volumeScan.IsCompleted)volumeScan=Task.Run(ScanPresentConsumers);
        return volumeScan.WaitAsync(TimeSpan.FromSeconds(60));
    }

    private const string HidClass="{745A17A0-74D3-11D0-B6FE-00A0C90F57DA}";
    private const uint PresentClass=0x100|0x200;
    [DllImport("cfgmgr32.dll",CharSet=CharSet.Unicode,ExactSpelling=true)]
    private static extern uint CM_Get_Device_ID_List_SizeW(out uint length,string filter,uint flags);
    [DllImport("cfgmgr32.dll",CharSet=CharSet.Unicode,ExactSpelling=true)]
    private static extern uint CM_Get_Device_ID_ListW(string filter,[Out] char[] buffer,uint length,uint flags);

    private static VolumeCandidate[] ScanPresentConsumers()
    {
        string[] instances;
        for(int attempt=0;;attempt++){
            uint result=CM_Get_Device_ID_List_SizeW(out uint length,HidClass,PresentClass);
            if(result!=0)throw new IOException($"读取 HID 设备数量失败 (CONFIGRET 0x{result:X})");
            var buffer=new char[length];
            result=CM_Get_Device_ID_ListW(HidClass,buffer,length,PresentClass);
            if(result==0){instances=new string(buffer).Split('\0',StringSplitOptions.RemoveEmptyEntries);break;}
            if(result!=0x1A||attempt>=3)throw new IOException($"读取 HID 设备列表失败 (CONFIGRET 0x{result:X})");
        }
        using var bios=Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"HARDWARE\DESCRIPTION\System\BIOS");
        string model=bios?.GetValue("SystemProductName") as string??"";
        using var devices=Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Enum");
        if(devices==null)throw new IOException("无法读取设备实例属性");
        var found=new List<VolumeCandidate>();
        foreach(string id in instances){
            using var instance=devices.OpenSubKey(id);
            if(instance?.GetValue("HardwareID") is not string[] hardware)continue;
            if(!hardware.Any(x=>x.Contains("UP:000C_U:0001",StringComparison.OrdinalIgnoreCase)||
                               x.Contains("HID_DEVICE_SYSTEM_CONSUMER",StringComparison.OrdinalIgnoreCase)))continue;
            string name=instance.GetValue("FriendlyName") as string??(instance.GetValue("DeviceDesc") as string)?.Split(';').Last()??id;
            found.Add(new VolumeCandidate(id,name,"Present","",model));
        }
        return found.ToArray();
    }
    internal string VolumeScanStatus {get;private set;}="";
    private bool volumeScanning;
    // Explicit UI action: scan the volume consumer without changing the input
    // device selection or the current volume mode.
    internal Task ScanVolumes()=>RefreshVolumes();
    private async Task RefreshVolumes(){if(volumeScanning||disposed||exitDraining)return;using var activity=operations.Enter();if(activity==null)return;volumeScanning=true;VolumeScanStatus=Localization.T("正在扫描音量子设备，可先验证机身按键");Changed?.Invoke();try{var found=await ScanVolumeDevices();if(disposed||exitDraining)return;Volumes=found;VolumeScanStatus=Localization.T(found.Length==0?"未找到音量子设备，当前无法启用屏蔽；可重新适配":"请选择机身音量子设备，再选择屏蔽方式");Changed?.Invoke();}catch(Exception error){Diagnostics.Error(error,"TabletButtons.VolumeScan");if(!disposed&&!exitDraining){VolumeScanStatus=error is TimeoutException?"音量子设备扫描超时，请重试扫描。":error.Message;Changed?.Invoke();}}finally{volumeScanning=false;}}
    internal async Task Adapt(){if(Busy||disposed||exitDraining)return;using var activity=operations.Enter();if(activity==null)return;adapting=true;ScanCompleted=false;InputSelected=false;seen=0;SetStatus("正在扫描机身按键设备",10);try{
        if(lease!=null){await lease.Stop();lease=null;if(exitDraining||disposed)return;SuppressionStatus="";store.Value.TabletButtons.VolumeMode="None";store.Save();}
        var inputs=await Task.Run(TabletHid.Scan);if(exitDraining||disposed)return;Inputs=inputs;SetStatus("正在匹配机身音量子设备",45);
        _ = RefreshVolumes();
        store.Value.TabletButtons.VolumeDevice="";
        ScanCompleted=true;store.Save();
        SetStatus(Inputs.Length==0?"未找到兼容的机身按键设备":"扫描完成，请选择机身按键输入设备进行测试",100);
    }catch(Exception error){Diagnostics.Error(error,"TabletButtons.Adapt");if(lease!=null)volumeReleaseUnconfirmed=true;if(!exitDraining&&!disposed)SetStatus("设备适配失败，请查看诊断记录",100);}finally{adapting=false;if(!exitDraining&&!disposed)Changed?.Invoke();}}
    private void CancelVerification(){verificationGeneration++;verificationDone?.TrySetResult(false);verificationDone=null;if(Verifying){Verifying=false;adapting=false;}}
    internal async Task Verify(){if(Busy||disposed||exitDraining||!Connected||!InputSelected)return;using var activity=operations.Enter();if(activity==null)return;int generation=++verificationGeneration;var completed=new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);verificationDone=completed;adapting=true;Verifying=true;seen=0;gestures.Reset();SetStatus("请依次短按电源、音量+、音量-，不要长按",80);try{
        try{await completed.Task.WaitAsync(TimeSpan.FromSeconds(60));}catch(TimeoutException){}
        if(!disposed&&generation==verificationGeneration)SetStatus(seen==7?"成功适配，电源、音量+、音量-三项验证均通过":"按键未全部响应，请更换机身按键输入设备选项后重新验证",100);
    }finally{if(generation==verificationGeneration){verificationDone=null;adapting=false;Verifying=false;gestures.Reset();Changed?.Invoke();}}}
    internal async Task SetMode(string mode,bool userRequestedElevation=false){if(Busy||disposed||exitDraining)return;if(mode is not ("None" or "Block" or "Power" or "Restore"))return;
        // A saved preference is not permission to elevate on every Host wake.
        if(mode is ("Block" or "Power")&&(!userRequestedElevation||TabletRuntime.InputPaused))return;using var activity=operations.Enter();if(activity==null)return;changingMode=true;Changed?.Invoke();try{
        if(lease!=null){await lease.Stop();lease=null;}if(exitDraining||disposed)return;
        if(savedAudio is {} priorAudio){savedAudio=null;await RestoreAudio(priorAudio);}if(exitDraining||disposed)return;
        if(mode is "Block" or "Power"){
            if(!Connected||string.IsNullOrEmpty(store.Value.TabletButtons.VolumeDevice))throw new InvalidOperationException("请先适配并选择机身音量子设备");
            lease=new();RefreshTimer();await lease.Start(store.Value.TabletButtons.VolumeDevice);if(exitDraining||disposed)return;
        }
        if(mode=="Restore"){var snapshot=await Task.Run(AudioEndpoint.Capture);if(exitDraining||disposed)return;baseline=snapshot;}store.Value.TabletButtons.VolumeMode=mode;store.Save();SetStatus(Connected?"机身按键已连接":"未连接");
    }catch(Exception error){Diagnostics.Error(error,"TabletButtons.Mode");if(exitDraining||disposed)return;SuppressionStatus=lease?.ReadStatus()??"";if(lease!=null){try{if(await lease.StopForHostExitAsync())lease=null;else{volumeReleaseUnconfirmed=true;if(lease.TryRetireUnmutatedExited())lease=null;}}catch(Exception failure){volumeReleaseUnconfirmed=true;Diagnostics.Error(failure,"TabletButtons.ModeCleanup");}}if(exitDraining||disposed)return;store.Value.TabletButtons.VolumeMode="None";store.Save();SetStatus("未启用音量屏蔽，请检查设备或权限");Status+=" · "+error.Message;Changed?.Invoke();}finally{changingMode=false;if(!exitDraining&&!disposed){RefreshTimer();Changed?.Invoke();}}}
    internal void Reconnect(){if(!Busy)RestartReader(manual:true);}
    internal async Task Reset(){if(Busy||exitDraining||disposed)return;using var activity=operations.Enter();if(activity==null)return;await SetMode("None");if(exitDraining||disposed||lease!=null)return;store.Value.TabletButtons.InputPath="";store.Value.TabletButtons.VolumeDevice="";store.Value.TabletButtons.UsagePage=1;store.Value.TabletButtons.Usage=13;int generation=readerGeneration;store.Save();if(generation==readerGeneration)RestartReader(manual:true);}
    // Sample while idle; a physical press freezes the pre-key state. Input delivery is independent.
    AudioEndpoint.Snapshot? baseline,savedAudio;bool audioBusy,audioRestoring;int audioEpoch;long sampled;
    async void SampleAudio(){if(disposed||exitDraining||store.Value.TabletButtons.VolumeMode!="Restore"||!Connected||(mask&6)!=0||audioBusy||audioRestoring||Environment.TickCount64-sampled<50)return;using var activity=operations.Enter();if(activity==null)return;audioBusy=true;int epoch=audioEpoch;sampled=Environment.TickCount64;try{var snapshot=await Task.Run(AudioEndpoint.Capture);if(!disposed&&!exitDraining&&(mask&6)==0&&epoch==audioEpoch)baseline=snapshot;}catch(Exception error){Diagnostics.Error(error,"TabletButtons.AudioSnapshot");}finally{audioBusy=false;}}
    void TrackAudio(int old,int current){if((old&6)==0&&(current&6)!=0){audioEpoch++;savedAudio=baseline;}if((old&6)!=0&&(current&6)==0&&savedAudio is {} before){savedAudio=null;_ = RestoreAudio(before);}}
    async Task RestoreAudio(AudioEndpoint.Snapshot before){using var activity=operations.Enter();if(activity==null){audioReleaseUnconfirmed=true;return;}audioEpoch++;audioRestoring=true;try{if(await Task.Run(()=>AudioEndpoint.Restore(before)))baseline=before;else audioReleaseUnconfirmed=true;}catch(Exception error){audioReleaseUnconfirmed=true;Diagnostics.Error(error,"TabletButtons.AudioRestore");}finally{audioRestoring=false;}}
    private bool exitDraining;
    internal void BeginHostExit(){
        if(exitDraining)return;exitDraining=true;operations.Close();
        // App.exiting is already set. Retire subscriptions before awaiting,
        // so a configuration or posture event cannot restart the reader.
        store.Changed-=SettingsChanged;TabletRuntime.Changed-=PostureChanged;
        readerGeneration++;CancelVerification();Connected=false;
        timer.Dispose();mask=0;gestures.Reset();try{readerCancel?.Cancel();}finally{lease?.RequestStop();}
    }
    internal async Task<bool> DrainForHostExitAsync(){
        if(disposed)return false;BeginHostExit();
        bool readerDone=true,volumeDone=true,audioDone=true,operationsDone=true,scanDone=true;
        try{await operations.Close().WaitAsync(TimeSpan.FromSeconds(3));}catch(Exception error){operationsDone=false;Diagnostics.Error(error,"TabletButtons.ExitOperations");}
        try{if(volumeScan!=null)await volumeScan.WaitAsync(TimeSpan.FromSeconds(2));}catch(Exception error){scanDone=volumeScan?.IsCompleted==true;Diagnostics.Error(error,"TabletButtons.ExitScan");}
        try{
            if(readerTask!=null)await readerTask.WaitAsync(TimeSpan.FromSeconds(2));
        }catch(OperationCanceledException){readerDone=readerTask?.IsCompleted==true;}
         catch(Exception error){readerDone=false;Diagnostics.Error(error,"TabletButtons.ExitReader");}
        try{
            if(lease!=null){volumeDone=operationsDone&&await lease.StopForHostExitAsync();if(volumeDone)lease=null;}
        }catch(Exception error){volumeDone=false;Diagnostics.Error(error,"TabletButtons.ExitVolume");}
        try{
            if(savedAudio is {} audio){audioDone=operationsDone&&await Task.Run(()=>AudioEndpoint.Restore(audio)).WaitAsync(TimeSpan.FromSeconds(2));if(audioDone)savedAudio=null;}
        }catch(Exception error){audioDone=false;Diagnostics.Error(error,"TabletButtons.ExitAudio");}
        if(readerDone){readerCancel?.Dispose();readerCancel=null;}
        Diagnostics.State("TabletButtons.ExitDrain",$"Reader={readerDone}; Operations={operationsDone}; Scan={scanDone}; VolumeRestored={volumeDone}; AudioRestored={audioDone}");
        return readerDone&&operationsDone&&scanDone&&volumeDone&&audioDone&&!volumeReleaseUnconfirmed&&!audioReleaseUnconfirmed&&!readerReleaseUnconfirmed&&TabletHid.ReleaseConfirmed;
    }
    public void Dispose(){if(disposed)return;BeginHostExit();disposed=true;
        // On an unconfirmed drain retain helper events/reader token until OS
        // teardown, rather than closing them under outstanding operations.
        Changed=null;
    }
}
