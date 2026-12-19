using System;
using System.Threading.Tasks;
using TouchAssistant.Native;
namespace TouchAssistant.UI;

// Runtime capabilities are separate from persisted settings. No legacy service is
// constructed just to populate a page. The native adapter will replace individual
// unavailable capabilities with explicit authorized requests.
internal interface ISettingsBackend {
    bool RuntimeAvailable {get;}
    bool InputAccess {get;}
    bool DialAvailable {get;}
    bool PhysicalRecordingAvailable {get;}
    void RefreshRuntime();
    bool DialVisible {get;}
    string DiagnosticStatus {get;}
    SystemInputControl? InputControl {get;}
    TabletButtonService? TabletButtons {get;}
    Task<NativeSettingsClient.TabletRuntimeSnapshot?> QueryTabletRuntimeAsync();
    Task<NativeSettingsClient.TabletScanGrant> ScanTabletSelectionAsync(Guid revision,System.Threading.CancellationToken cancellation);
    Task EndTabletSelectionAsync(Guid token);
    Task CommitTabletSelectionAsync(Guid token,int reader,int volume);
    void TabletSelectionSaved();
    Task SetTabletVolumeModeAsync(Guid revision,byte mode);
    Task<NativeSettingsClient.TabletVerificationSnapshot> VerifyTabletAsync(Guid revision,IProgress<NativeSettingsClient.TabletVerificationSnapshot> progress,System.Threading.CancellationToken cancellation);
    IDisposable? RecordPhysicalKeyboard(Action<int> callback);
    IDisposable? RecordPhysicalGamepad(Action<uint> callback);
    void SetDialVisible(bool visible);
    Task<bool> EditGamepadAsync(bool editing,int layout,Guid revision);
    void CancelGamepadEdit();
    void GamepadEditSaved();
    void ShowTopEdgeHint();
    void ReleaseSettingsVisuals();
    void RestartElevated();
    void ReopenSettings();
    void Report(string message);
}
// Ordinary settings can edit the exclusive settings store without owning system input.
internal sealed class StartupSettingsBackend(Action reopen,Action<string> report,Action retry,bool readOnly) : ISettingsBackend {
    internal Action Retry=>retry;
    internal bool ReadOnly=>readOnly;
    public bool RuntimeAvailable=>false;
    public bool InputAccess=>false;
    public bool DialAvailable=>false;
    public bool PhysicalRecordingAvailable=>false;
    public bool DialVisible=>false;
    public string DiagnosticStatus=>"Settings available; input runtime unavailable.";
    public SystemInputControl? InputControl=>null;
    public TabletButtonService? TabletButtons=>null;
    public void RefreshRuntime(){}
    private static InvalidOperationException Unavailable()=>new("TouchToys 输入服务尚未连接。");
    public Task<NativeSettingsClient.TabletRuntimeSnapshot?> QueryTabletRuntimeAsync()=>Task.FromResult<NativeSettingsClient.TabletRuntimeSnapshot?>(null);
    public Task<NativeSettingsClient.TabletScanGrant> ScanTabletSelectionAsync(Guid revision,System.Threading.CancellationToken cancellation)=>Task.FromException<NativeSettingsClient.TabletScanGrant>(Unavailable());
    public Task EndTabletSelectionAsync(Guid token)=>Task.CompletedTask;
    public Task CommitTabletSelectionAsync(Guid token,int reader,int volume)=>Task.FromException(Unavailable());
    public void TabletSelectionSaved(){}
    public Task SetTabletVolumeModeAsync(Guid revision,byte mode)=>Task.FromException(Unavailable());
    public Task<NativeSettingsClient.TabletVerificationSnapshot> VerifyTabletAsync(Guid revision,IProgress<NativeSettingsClient.TabletVerificationSnapshot> progress,System.Threading.CancellationToken cancellation)=>Task.FromException<NativeSettingsClient.TabletVerificationSnapshot>(Unavailable());
    public IDisposable? RecordPhysicalKeyboard(Action<int> callback)=>null;
    public IDisposable? RecordPhysicalGamepad(Action<uint> callback)=>null;
    public void SetDialVisible(bool visible){}
    public Task<bool> EditGamepadAsync(bool editing,int layout,Guid revision)=>Task.FromResult(false);
    public void CancelGamepadEdit(){}
    public void GamepadEditSaved(){}
    public void ShowTopEdgeHint(){}
    public void ReleaseSettingsVisuals(){}
    public void RestartElevated(){}
    public void ReopenSettings()=>reopen();
    public void Report(string message)=>report(message);
}
internal sealed class LegacySettingsBackend : ISettingsBackend {
    private App Owner=>App.CurrentApp;
    public bool RuntimeAvailable=>true;
    public bool InputAccess=>GlobalTouchGestures.HasAccess();
    public bool DialAvailable=>true;
    public bool PhysicalRecordingAvailable=>true;
    public void RefreshRuntime(){}
    public bool DialVisible=>Owner.DialVisible;
    public string DiagnosticStatus=>Owner.DiagnosticStatus;
    public SystemInputControl InputControl=>Owner.InputControl;
    public TabletButtonService? TabletButtons=>Owner.TabletButtons;
    public Task<NativeSettingsClient.TabletRuntimeSnapshot?> QueryTabletRuntimeAsync()=>Task.FromResult<NativeSettingsClient.TabletRuntimeSnapshot?>(null);
    public Task<NativeSettingsClient.TabletScanGrant> ScanTabletSelectionAsync(Guid revision,System.Threading.CancellationToken cancellation)=>
        Task.FromException<NativeSettingsClient.TabletScanGrant>(new InvalidOperationException("Legacy tablet scan uses its existing service."));
    public Task EndTabletSelectionAsync(Guid token)=>Task.CompletedTask;
    public Task CommitTabletSelectionAsync(Guid token,int reader,int volume)=>Task.FromException(new InvalidOperationException("Legacy tablet selection uses its existing service."));
    public void TabletSelectionSaved(){}
    public Task SetTabletVolumeModeAsync(Guid revision,byte mode)=>Task.FromException(new InvalidOperationException("Legacy tablet mode uses its existing service."));
    public Task<NativeSettingsClient.TabletVerificationSnapshot> VerifyTabletAsync(Guid revision,IProgress<NativeSettingsClient.TabletVerificationSnapshot> progress,System.Threading.CancellationToken cancellation)=>
        Task.FromException<NativeSettingsClient.TabletVerificationSnapshot>(new InvalidOperationException("Legacy tablet verification uses its existing service."));
    public IDisposable? RecordPhysicalKeyboard(Action<int> callback)=>Owner.RecordPhysicalKeyboard(callback);
    public IDisposable? RecordPhysicalGamepad(Action<uint> callback)=>Owner.RecordPhysicalGamepad(callback);
    public void SetDialVisible(bool visible){if(visible!=DialVisible)Owner.ShowDial();}
    public Task<bool> EditGamepadAsync(bool editing,int layout,Guid revision){Owner.EditGamepad(editing);return Task.FromResult(true);}
    public void CancelGamepadEdit(){}
    public void GamepadEditSaved(){}
    public void ShowTopEdgeHint()=>Owner.ShowTopEdgeHint();
    public void ReleaseSettingsVisuals(){}
    public void RestartElevated()=>Owner.RestartElevated();
    public void ReopenSettings()=>Owner.ReopenSettings();
    public void Report(string message)=>Owner.Report(message);
}
internal sealed class IsolatedSettingsBackend(Action<bool,string?> reopen,Action<string> report,NativeOwnerLifetime owner) : ISettingsBackend {
    public bool RuntimeAvailable=>false;
    // The UI host's token is not the native input engine's authorization.
    public bool InputAccess=>false;
    private readonly NativeSettingsClient native=new(".ManualNativeTest",owner:owner);
    private byte dialState;
    public bool DialAvailable=>(dialState&1)!=0;
    public bool PhysicalRecordingAvailable=>true; // actual admission remains native and focus-scoped
    public bool DialVisible=>(dialState&2)!=0;
    public void RefreshRuntime(){
        try{dialState=native.DialState();}
        catch(Exception error)when(error is System.IO.IOException or System.OperationCanceledException or UnauthorizedAccessException){dialState=0;}
    }
    public string DiagnosticStatus{
        get{
            try{
                var mode=native.QuerySettingsRuntimeAsync().GetAwaiter().GetResult();
                return mode switch{
                    NativeSettingsClient.SettingsRuntimeMode.LayoutOnly=>"Native core: layout-only; system input not enabled.",
                    NativeSettingsClient.SettingsRuntimeMode.RelayRunning=>"Native core: relay running; settings input actions remain separately gated.",
                    _=>"Native core: inactive or suspended."
                };
            }catch(Exception error)when(error is System.IO.IOException or OperationCanceledException or UnauthorizedAccessException){
                return "Native core runtime status unavailable.";
            }
        }
    }
    public SystemInputControl? InputControl=>null;
    public TabletButtonService? TabletButtons=>null;
    public Task<NativeSettingsClient.TabletScanGrant> ScanTabletSelectionAsync(Guid revision,System.Threading.CancellationToken cancellation)=>
        native.ScanTabletSelectionAsync(revision,cancellation);
    public Task EndTabletSelectionAsync(Guid token)=>native.EndTabletScanAsync(token);
    public Task CommitTabletSelectionAsync(Guid token,int reader,int volume)=>native.CommitTabletSelectionAsync(token,reader,volume);
    public void TabletSelectionSaved()=>reopen(true,"\u7535\u6e90\u952e\u53ca\u97f3\u91cf\u952e");
    public Task SetTabletVolumeModeAsync(Guid revision,byte mode)=>native.SetTabletVolumeModeAsync(revision,mode);
    public Task<NativeSettingsClient.TabletVerificationSnapshot> VerifyTabletAsync(Guid revision,IProgress<NativeSettingsClient.TabletVerificationSnapshot> progress,System.Threading.CancellationToken cancellation)=>
        native.VerifyTabletAsync(revision,progress,cancellation);
    public async Task<NativeSettingsClient.TabletRuntimeSnapshot?> QueryTabletRuntimeAsync(){
        try{return await native.QueryTabletRuntimeAsync();}
        catch(Exception error)when(error is System.IO.IOException or OperationCanceledException or UnauthorizedAccessException){
            TouchAssistant.Services.Diagnostics.Error(error,"NativeTablet.Status");return null;
        }
    }
    public IDisposable? RecordPhysicalKeyboard(Action<int> callback)=>StartRecording(1,value=>callback((int)value));
    public IDisposable? RecordPhysicalGamepad(Action<uint> callback)=>StartRecording(2,callback);
    private IDisposable? StartRecording(byte kind,Action<uint> callback){
        try{return NativePhysicalRecording.Start(native,kind,callback);}
        catch(Exception error)when(error is System.IO.IOException or OperationCanceledException or UnauthorizedAccessException or System.Threading.WaitHandleCannotBeOpenedException){
            TouchAssistant.Services.Diagnostics.Error(error,"NativePhysicalRecording.Start");return null;
        }
    }
    public void SetDialVisible(bool visible){
        if(!DialAvailable){Unavailable();return;}
        try{dialState=native.DialState(visible);if(!DialAvailable||DialVisible!=visible)Unavailable();}
        catch(Exception error)when(error is System.IO.IOException or System.OperationCanceledException or UnauthorizedAccessException){dialState=0;report(error.Message);}
    }
    private Guid gamepadEditToken;
    private bool gamepadEditBusy,gamepadEditAttempted;internal bool GamepadEditUnconfirmed=>gamepadEditBusy||gamepadEditAttempted;
    public async Task<bool> EditGamepadAsync(bool editing,int layout,Guid revision){
        if(gamepadEditBusy)return false;
        if(editing&&Core.RegisteredOneShot.RetirementFault){report("Previous native scope release is not confirmed.");return false;}
        gamepadEditBusy=true;
        try{
            if(editing){
                if(gamepadEditToken!=Guid.Empty)return true;
                if(gamepadEditAttempted){report("Previous native gamepad edit release is not confirmed.");return false;}
                gamepadEditAttempted=true;
                gamepadEditToken=await native.BeginGamepadEditAsync(revision,layout);
                return true;
            }
            if(gamepadEditToken==Guid.Empty){report("Start editing a global gamepad layout before saving.");return false;}
            await native.CommitGamepadEditAsync(gamepadEditToken);
            gamepadEditToken=Guid.Empty;gamepadEditAttempted=false;return true;
        }catch(Exception error)when(error is System.IO.IOException or OperationCanceledException or UnauthorizedAccessException or ArgumentException){
            // A lost reply is not confirmation. Cancel only our own edit.
            try{if(gamepadEditAttempted){if(native.OwnerExited)Core.RegisteredOneShot.RecordFault();else await native.CancelGamepadEditAsync(gamepadEditToken);gamepadEditToken=Guid.Empty;gamepadEditAttempted=false;}}
            catch(Exception cancelError)when(cancelError is System.IO.IOException or OperationCanceledException or UnauthorizedAccessException){
                Core.RegisteredOneShot.RecordFault();TouchAssistant.Services.Diagnostics.Error(cancelError,"NativeGamepadEdit.Cancel");
            }
            report(error.Message);return false;
        }finally{gamepadEditBusy=false;}
    }
    public void CancelGamepadEdit(){
        if(native.OwnerExited){if(gamepadEditAttempted||gamepadEditBusy)Core.RegisteredOneShot.RecordFault();gamepadEditToken=Guid.Empty;gamepadEditAttempted=false;return;}
        if(gamepadEditBusy)throw new InvalidOperationException("A gamepad layout request is still completing.");
        if(!gamepadEditAttempted)return;
        try{native.CancelGamepadEditAsync(gamepadEditToken).GetAwaiter().GetResult();gamepadEditToken=Guid.Empty;gamepadEditAttempted=false;}
        catch(Exception error)when(error is System.IO.IOException or OperationCanceledException or UnauthorizedAccessException){
            // Exact process/window lifetime cancellation is still active.
            Core.RegisteredOneShot.RecordFault();TouchAssistant.Services.Diagnostics.Error(error,"NativeGamepadEdit.Close");throw;
        }
    }
    public void GamepadEditSaved()=>reopen(true,"\u5207\u6362\u6447\u6746\u548c\u6309\u94ae");
    private TopEdgeHint? topEdgeHint;
    public void ShowTopEdgeHint(){
        try{(topEdgeHint??=new TopEdgeHint()).Show();}
        catch(Exception error){TouchAssistant.Services.Diagnostics.Error(error,"TopEdgeHint.Settings");report(error.Message);}
    }
    public void ReleaseSettingsVisuals(){topEdgeHint?.Dispose();topEdgeHint=null;}
    public void RestartElevated()=>Unavailable();
    public void ReopenSettings()=>reopen(false,null);
    public void Report(string message)=>report(message);
    private void Unavailable()=>report("Native runtime action is not connected in this acceptance build.");
}