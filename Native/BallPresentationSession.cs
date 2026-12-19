using System;
using System.IO;
using System.Collections.Generic;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32.SafeHandles;
namespace TouchAssistant.Native;

// Passive acceptance only. Retain guard until process exit, even on failed
// acquire/close, so a new native owner cannot overlap any surviving HWND.
internal sealed class BallPresentationSession : IDisposable {
    private static readonly object processGuardGate=new();
    private static PresentationProcessGuard? processGuard;
    private sealed class ServerWait:WaitHandle {
        internal ServerWait(SafeWaitHandle handle){SafeWaitHandle=handle;}
    }
    [DllImport("kernel32.dll",SetLastError=true)]
    [return:MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetNamedPipeServerProcessId(SafePipeHandle pipe,out uint pid);
    [DllImport("kernel32.dll",SetLastError=true)]
    private static extern SafeWaitHandle OpenProcess(uint access,bool inherit,uint pid);
    private readonly object resourceGate=new();
    private ServerWait? server;
    private EventWaitHandle? revoked,changed;
    private readonly CancellationTokenSource visualLifetime=new();
    private Core.RegisteredOneShot? serverRegistration,revokeRegistration;
    private readonly Core.AsyncWorkLifetime callbacks=new(),ipcWork=new();
    private int stopped,disposed;
    private readonly BallPointerQueue pointerQueue=new();
    private readonly SemaphoreSlim exchangeGate=new(1,1);
    private bool sending;
    private uint sequence;
    private Action<NativeSettingsClient.BallVisual>? visualUpdate;
    private Action<NativeSettingsClient.DialVisual>? dialVisualUpdate;
    private enum Component{Ball,Dial,Pad,Ark,Gamepad}
    private Component component;
    private uint serverPid;
    private readonly Queue<PresentationSlottedContacts.Sample> gamepadQueue=new(32);
    private Action<NativeSettingsClient.GamepadVisual>? gamepadVisualUpdate;
    internal NativeSettingsClient.GamepadPresentationGrant GamepadGrant {get;private set;}=null!;
    internal NativeSettingsClient.GamepadNodeInventory GamepadInventory {get;private set;}=null!;
    internal uint GamepadGeneration {get;private set;}=1;
    private bool gamepadSwitching;
    private Action? gamepadReleaseWindows,gamepadBuildWindows;
    private Action<NativeSettingsClient.GamepadVisual>? gamepadPrepareWindows;
    private Func<Task>? gamepadPrepareGlass;
    private Action<bool>? gamepadSelectorUpdate;
    private Action<NativeSettingsClient.ArkVisual>? arkVisualUpdate;
    internal NativeSettingsClient.ArkPresentationGrant ArkGrant {get;private set;}=null!;
    private readonly Queue<PresentationRawContacts.Sample> rawQueue=new(32);
    private Action<NativeSettingsClient.PadVisual>? padVisualUpdate;
    internal NativeSettingsClient.PadPresentationGrant PadGrant {get;private set;}=null!;
    private Action? visualFailed;
    private NativeSettingsClient? visualClient;
    internal NativeSettingsClient.BallPresentationGrant Grant {get;private set;}=null!;
    internal NativeSettingsClient.DialPresentationGrant DialGrant {get;private set;}=null!;
    internal bool Live{get{lock(resourceGate)return Volatile.Read(ref stopped)==0&&server!=null&&revoked!=null&&!server.WaitOne(0)&&!revoked.WaitOne(0);}}
    internal bool SharedOnly {get;private set;}
    internal bool SharedUnavailable(string reason){if(SharedOnly)throw new IOException("SharedOnly "+component+": "+reason);return false;}
    internal async Task AcquireAsync(Action stop,bool dial=false,bool pad=false,bool ark=false,bool gamepad=false,bool sharedOnly=false){
        if(Volatile.Read(ref disposed)!=0)throw new ObjectDisposedException(nameof(BallPresentationSession));
        if((dial?1:0)+(pad?1:0)+(ark?1:0)+(gamepad?1:0)>1)throw new ArgumentException("Choose one presentation component.");
        component=gamepad?Component.Gamepad:ark?Component.Ark:pad?Component.Pad:dial?Component.Dial:Component.Ball;
        SharedOnly=sharedOnly;byte[]? proof=null;
        lock(processGuardGate){
            if(processGuard!=null)throw new InvalidOperationException("Presentation already attempted in this process.");
            var guardRole=component switch {
                Component.Ball=>PresentationGuardRole.Ball,Component.Dial=>PresentationGuardRole.Dial,
                Component.Pad=>PresentationGuardRole.Pad,Component.Ark=>PresentationGuardRole.Ark,
                Component.Gamepad=>PresentationGuardRole.Gamepad,_=>throw new InvalidOperationException("Invalid presentation role.")
            };
            processGuard=sharedOnly?PresentationProcessGuard.AcquireShared(guardRole):PresentationProcessGuard.Acquire(guardRole);
            if(sharedOnly){
                var p=processGuard.Proof;proof=new byte[25];proof[0]=2;
                System.Buffers.Binary.BinaryPrimitives.WriteUInt64LittleEndian(proof.AsSpan(1),p.Legacy);
                System.Buffers.Binary.BinaryPrimitives.WriteUInt64LittleEndian(proof.AsSpan(9),p.Mode);
                System.Buffers.Binary.BinaryPrimitives.WriteUInt64LittleEndian(proof.AsSpan(17),p.Role);
            }
        }
        var client=new NativeSettingsClient(".ManualNativeTest",visualLifetime.Token,scope:ipcWork);
        void Connected(NamedPipeClientStream pipe){lock(resourceGate){
            if(Volatile.Read(ref disposed)!=0||!GetNamedPipeServerProcessId(pipe.SafePipeHandle,out var pid)||pid==0)throw new IOException("Native owner identity unavailable.");
            if(server!=null){if(pid!=serverPid||server.WaitOne(0))throw new IOException("Native owner changed or exited.");return;}
            var handle=OpenProcess(0x00100000,false,pid);
            if(handle.IsInvalid){handle.Dispose();throw new IOException("Native owner lifetime unavailable.");}
            serverPid=pid;server=new ServerWait(handle);
            if(server.WaitOne(0))throw new IOException("Native owner already exited.");
        }}
        Guid token;
        if(gamepad){GamepadGrant=await client.AcquireGamepadPresentationAsync(Connected,proof);token=GamepadGrant.Token;}
        else if(ark){ArkGrant=await client.AcquireArkPresentationAsync(Connected,proof);token=ArkGrant.Token;}
        else if(pad){PadGrant=await client.AcquirePadPresentationAsync(Connected,proof);token=PadGrant.Token;}
        else if(dial){DialGrant=await client.AcquireDialPresentationAsync(Connected,proof);token=DialGrant.Token;}
        else{Grant=await client.AcquireBallPresentationAsync(Connected,proof);token=Grant.Token;}
        lock(resourceGate){
        if(Volatile.Read(ref disposed)!=0)throw new ObjectDisposedException(nameof(BallPresentationSession));
        revoked=EventWaitHandle.OpenExisting(@"Local\TouchToys.Ball.Presentation.Revoke."+token.ToString("B").ToUpperInvariant());
        changed=EventWaitHandle.OpenExisting(@"Local\TouchToys.Ball.Presentation.Changed."+token.ToString("B").ToUpperInvariant());
        if(!Live)throw new IOException("Presentation grant was revoked or native owner exited.");
        void End(){if(Interlocked.Exchange(ref stopped,1)==0)stop();}
        serverRegistration=new Core.RegisteredOneShot(server!,callbacks,End);
        revokeRegistration=new Core.RegisteredOneShot(revoked,callbacks,End);
        if(!Live)throw new IOException("Presentation grant is no longer live.");
        }
        if(gamepad){
            var inventory=await client.QueryGamepadNodesAsync(VerifyOwner);
            if(!Live||inventory.Header.Layout!=GamepadGrant.Header.Layout||!inventory.Leased||inventory.Visible||
                System.Linq.Enumerable.Count(inventory.Nodes,n=>n.Key.Role==GamepadPresentationNodeRole.Control)!=GamepadGrant.Header.Count)throw new IOException("Gamepad grant does not match hidden native inventory.");
            GamepadInventory=inventory;
        }
    }
    internal uint BackendPid=>serverPid;
    internal async Task<NativeSettingsClient.SharedBackdropOffer?> AcquireSharedBackdropAsync(){
        if(component is not (Component.Ball or Component.Dial or Component.Pad or Component.Ark or Component.Gamepad)||!Live)throw new IOException("Shared presentation not live.");
        var client=new NativeSettingsClient(".ManualNativeTest",visualLifetime.Token,scope:ipcWork);
        // Caller adopts any returned handles even if the lease was revoked
        // during the exchange; do not discard an offer as a value.
        return await client.AcquireSharedBackdropAsync(component==Component.Dial?DialGrant.Token:component==Component.Pad?PadGrant.Token:component==Component.Ark?ArkGrant.Token:component==Component.Gamepad?GamepadGrant.Token:Grant.Token,VerifyOwner);
    }
    internal async Task<BallGlassStyle?> ReserveGlassAsync(){
        if(SharedOnly)throw new IOException("SharedOnly presentation cannot fall back to exclusive capture.");
        if(component is not (Component.Ball or Component.Dial or Component.Ark or Component.Pad or Component.Gamepad)||!Live)throw new IOException("Glass presentation not live.");
        var client=new NativeSettingsClient(".ManualNativeTest",visualLifetime.Token,scope:ipcWork);
        var style=await client.ReserveBallGlassAsync(component==Component.Gamepad?GamepadGrant.Token:component==Component.Pad?PadGrant.Token:component==Component.Ark?ArkGrant.Token:component==Component.Dial?DialGrant.Token:Grant.Token,VerifyOwner);
        if(!Live)throw new IOException("Ball presentation revoked during glass reservation.");
        return style;
    }
    internal async Task WatchVisualAsync(Action<NativeSettingsClient.BallVisual> update,Action failed){
        if(component!=Component.Ball)throw new InvalidOperationException("Wrong presentation component.");
        visualUpdate=update; await WatchAsync(failed);
    }
    internal async Task WatchDialVisualAsync(Action<NativeSettingsClient.DialVisual> update,Action failed){
        if(component!=Component.Dial)throw new InvalidOperationException("Wrong presentation component.");
        dialVisualUpdate=update; await WatchAsync(failed);
    }
    internal async Task WatchPadVisualAsync(Action<NativeSettingsClient.PadVisual> update,Action failed){
        if(component!=Component.Pad)throw new InvalidOperationException("Wrong presentation component.");
        padVisualUpdate=update;await WatchAsync(failed);
    }
    internal async Task WatchArkVisualAsync(Action<NativeSettingsClient.ArkVisual> update,Action failed){
        if(component!=Component.Ark)throw new InvalidOperationException("Wrong presentation component.");
        arkVisualUpdate=update;await WatchAsync(failed);
    }
    internal async Task ResumeGamepadSharedAsync(){
        if(component!=Component.Gamepad||!Live)throw new IOException("Gamepad shared presentation not live.");
        var client=new NativeSettingsClient(".ManualNativeTest",visualLifetime.Token,scope:ipcWork);
        await client.ResumeGamepadSharedAsync(GamepadGrant.Token,GamepadGeneration,VerifyOwner);
        if(!Live)throw new IOException("Gamepad shared presentation revoked during resume.");
    }
    internal async Task PrepareGamepadWindowsAsync(Action<NativeSettingsClient.GamepadVisual> prepare,Func<Task> prepareGlass){
        if(component!=Component.Gamepad||!Live)throw new IOException("Gamepad presentation not live.");
        var client=new NativeSettingsClient(".ManualNativeTest",visualLifetime.Token,scope:ipcWork);
        var state=await client.ReadGamepadVisualAsync(GamepadGrant.Token,VerifyOwner);
        if(!Live||state.Header.Layout!=GamepadInventory.Header.Layout||state.Header.Count!=System.Linq.Enumerable.Count(GamepadInventory.Nodes,n=>n.Key.Role==GamepadPresentationNodeRole.Control))throw new IOException("Invalid initial Gamepad visual.");
        prepare(state);
        if(!Live)throw new IOException("Gamepad presentation revoked before registration.");
        await client.RegisterGamepadWindowsAsync(GamepadGrant.Token,GamepadGeneration,VerifyOwner);
        if(!Live)throw new IOException("Gamepad presentation revoked during registration.");
        await prepareGlass();
        if(!Live)throw new IOException("Gamepad presentation revoked during glass preparation.");
    }
    internal async Task WatchGamepadVisualAsync(Action<NativeSettingsClient.GamepadVisual> update,Action failed,
        Action releaseWindows,Action buildWindows,Action<NativeSettingsClient.GamepadVisual> prepareWindows,Func<Task> prepareGlass,Action<bool> selectorUpdate){
        if(component!=Component.Gamepad)throw new InvalidOperationException("Wrong presentation component.");
        gamepadVisualUpdate=update;gamepadReleaseWindows=releaseWindows;gamepadBuildWindows=buildWindows;
        gamepadPrepareWindows=prepareWindows;gamepadPrepareGlass=prepareGlass;gamepadSelectorUpdate=selectorUpdate;await WatchAsync(failed);
    }
    // Only called under exchangeGate, with no old-generation input sent after release.
    private async Task UpdateGamepadAsync(NativeSettingsClient.GamepadVisual state){
        if(!Live||visualLifetime.IsCancellationRequested)return;
        if(state.Header.Layout!=GamepadInventory.Header.Layout)throw new IOException("Gamepad visual layout changed without acknowledgement.");
        if(!Array.Exists(GamepadInventory.Nodes,n=>n.Key.Role==GamepadPresentationNodeRole.Selector)){
            gamepadVisualUpdate?.Invoke(state);return;
        }
        var transition=await visualClient!.QueryGamepadTransitionAsync(GamepadGrant.Token,VerifyOwner);
        if(!Live||visualLifetime.IsCancellationRequested)return;
        if(transition.Generation!=GamepadGeneration)throw new IOException("Gamepad transition generation mismatch.");
        if(transition.Release is not { } ticket){
            gamepadSelectorUpdate?.Invoke(transition.SelectorPressed);gamepadVisualUpdate?.Invoke(state);return;
        }
        if(gamepadQueue.Count!=0||gamepadSwitching||GamepadGeneration==uint.MaxValue||
            gamepadReleaseWindows==null||gamepadBuildWindows==null||gamepadPrepareWindows==null||gamepadPrepareGlass==null)
            throw new IOException("Gamepad layout release cannot be completed safely.");
        gamepadSwitching=true;
        try{
            gamepadReleaseWindows();
            if(!Live||visualLifetime.IsCancellationRequested)return;
            var next=await visualClient.AcknowledgeGamepadReleaseAsync(GamepadGrant.Token,ticket,VerifyOwner);
            if(!Live||visualLifetime.IsCancellationRequested)return;
            if(!Array.Exists(next.Nodes,n=>n.Key.Role==GamepadPresentationNodeRole.Selector))throw new IOException("Prepared layout lacks the selector.");
            GamepadInventory=next;GamepadGeneration++;
            gamepadBuildWindows();
            if(!Live||visualLifetime.IsCancellationRequested)return;
            await PrepareGamepadWindowsAsync(gamepadPrepareWindows,gamepadPrepareGlass);
            if(!Live||visualLifetime.IsCancellationRequested)return;
            var ready=await visualClient.ReadGamepadVisualAsync(GamepadGrant.Token,VerifyOwner);
            if(!Live||visualLifetime.IsCancellationRequested)return;
            gamepadSwitching=false;
            gamepadSelectorUpdate?.Invoke(false);gamepadVisualUpdate?.Invoke(ready);
        }finally{gamepadSwitching=false;}
    }
    private void VerifyOwner(NamedPipeClientStream pipe){
        if(!Live||!GetNamedPipeServerProcessId(pipe.SafePipeHandle,out var pid)||pid!=serverPid)
            throw new IOException("Presentation native owner changed.");
    }
    private async Task WatchAsync(Action failed){
        visualFailed=failed;
        visualClient=new NativeSettingsClient(".ManualNativeTest",visualLifetime.Token,scope:ipcWork);
        try{
            while(Live&&!visualLifetime.IsCancellationRequested){
                await exchangeGate.WaitAsync(visualLifetime.Token);
                try{
                    if(component==Component.Gamepad){
                        var gamepad=await visualClient.ReadGamepadVisualAsync(GamepadGrant.Token,VerifyOwner);
                        if(!Live||visualLifetime.IsCancellationRequested)return;
                        await UpdateGamepadAsync(gamepad);
                    }else if(component==Component.Ark){
                        var ark=await visualClient.ReadArkVisualAsync(ArkGrant.Token,VerifyOwner);
                        if(!Live||visualLifetime.IsCancellationRequested)return;
                        arkVisualUpdate?.Invoke(ark);
                    }else if(component==Component.Pad){
                        var pad=await visualClient.ReadPadVisualAsync(PadGrant.Token,VerifyOwner);
                        if(!Live||visualLifetime.IsCancellationRequested)return;
                        padVisualUpdate?.Invoke(pad);
                    }else if(component==Component.Dial){
                        var dial=await visualClient.ReadDialVisualAsync(DialGrant.Token);
                        if(!Live||visualLifetime.IsCancellationRequested)return;
                        dialVisualUpdate?.Invoke(dial);
                    }else{
                        var state=await visualClient.ReadBallVisualAsync(Grant.Token);
                    if(!Live||visualLifetime.IsCancellationRequested)return;
                        visualUpdate?.Invoke(state);
                    }
                }finally{exchangeGate.Release();}
                await Core.RegisteredOneShot.WaitAsync(changed!,visualLifetime.Token);
            }
        }catch(OperationCanceledException)when(visualLifetime.IsCancellationRequested){}
        catch(Exception){FailVisual();}
    }
    private void FailVisual(){
        if(visualLifetime.IsCancellationRequested)return;
        visualLifetime.Cancel();pointerQueue.Clear();rawQueue.Clear();gamepadQueue.Clear();
        visualFailed?.Invoke();
    }
    internal void ForwardPointer(uint phase,int x,int y){
        if(visualLifetime.IsCancellationRequested)return;
        if(component is Component.Pad or Component.Ark or Component.Gamepad||!Live||visualClient==null||!pointerQueue.Enqueue(phase,x,y)){FailVisual();return;}
        if(!sending){sending=true;_=PumpPointersAsync();}
    }
    internal void ForwardArkPointer(int slot,uint phase,int x,int y){
        if(visualLifetime.IsCancellationRequested)return;
        if(component!=Component.Ark||!Live||visualClient==null||!pointerQueue.Enqueue(phase,x,y,slot)){FailVisual();return;}
        if(!sending){sending=true;_=PumpPointersAsync();}
    }
    internal bool ForwardRawPointer(PresentationRawContacts.Sample sample){
        if(component!=Component.Pad||visualLifetime.IsCancellationRequested||!Live||visualClient==null||rawQueue.Count>=32){FailVisual();return false;}
        rawQueue.Enqueue(sample);
        if(!sending){sending=true;_=PumpPointersAsync();}
        return true;
    }
    internal bool ForwardGamepadPointer(PresentationSlottedContacts.Sample sample){
        if(component!=Component.Gamepad||visualLifetime.IsCancellationRequested||!Live||visualClient==null||gamepadSwitching||sample.Generation!=GamepadGeneration||gamepadQueue.Count>=32){FailVisual();return false;}
        gamepadQueue.Enqueue(sample);
        if(!sending){sending=true;_=PumpPointersAsync();}
        return true;
    }
    private async Task PumpPointersAsync(){
        try{
            while(Live&&!visualLifetime.IsCancellationRequested&&(component==Component.Gamepad?gamepadQueue.Count>0:component==Component.Pad?rawQueue.Count>0:pointerQueue.Count>0)){
                await exchangeGate.WaitAsync(visualLifetime.Token);
                try{
                    if(component==Component.Gamepad){
                        if(gamepadQueue.Count==0)continue;
                        var batch=new PresentationSlottedContacts.Sample[Math.Min(8,gamepadQueue.Count)];
                        for(int i=0;i<batch.Length;i++)batch[i]=gamepadQueue.Dequeue();
                        var gamepad=await visualClient!.GamepadPointerBatchAsync(GamepadGrant.Token,batch,VerifyOwner);
                        if(!Live||visualLifetime.IsCancellationRequested)return;
                        await UpdateGamepadAsync(gamepad);continue;
                    }
                    if(component==Component.Pad){
                        if(rawQueue.Count==0)continue;
                        // Drain only immediately pending samples; no timer, wait, or dropped transitions.
                        var batch=new PresentationRawContacts.Sample[Math.Min(8,rawQueue.Count)];
                        for(int i=0;i<batch.Length;i++)batch[i]=rawQueue.Dequeue();
                        var pad=await visualClient!.PadPointerBatchAsync(PadGrant.Token,batch,VerifyOwner);
                        if(!Live||visualLifetime.IsCancellationRequested)return;
                        padVisualUpdate?.Invoke(pad);continue;
                    }
                    // Take after waiting, so all adjacent pending moves can coalesce.
                    if(!pointerQueue.TryTake(out var sample))continue;
                    if(sequence==uint.MaxValue)throw new IOException("Presentation sequence exhausted.");
                    if(component==Component.Ark){
                        var ark=await visualClient!.ArkPointerAsync(ArkGrant.Token,sample.Slot,sample.Phase,++sequence,sample.X,sample.Y,VerifyOwner);
                        if(!Live||visualLifetime.IsCancellationRequested)return;
                        arkVisualUpdate?.Invoke(ark);
                    }else if(component==Component.Dial){
                        var dial=await visualClient!.DialPointerAsync(DialGrant.Token,sample.Phase,++sequence,sample.X,sample.Y);
                        if(!Live||visualLifetime.IsCancellationRequested)return;
                        dialVisualUpdate?.Invoke(dial);
                    }else{
                        var state=await visualClient!.BallPointerAsync(Grant.Token,sample.Phase,++sequence,sample.X,sample.Y);
                    if(!Live||visualLifetime.IsCancellationRequested)return;
                        visualUpdate?.Invoke(state);
                    }
                }finally{exchangeGate.Release();}
            }
        }catch(OperationCanceledException)when(visualLifetime.IsCancellationRequested){}
        catch(Exception){FailVisual();}
        finally{sending=false;}
    }
    public void Dispose(){
        if(Interlocked.Exchange(ref disposed,1)!=0)return;
        Interlocked.Exchange(ref stopped,1);var drained=callbacks.Close();var ipcDrained=ipcWork.Close();
        visualLifetime.Cancel();pointerQueue.Clear();rawQueue.Clear();gamepadQueue.Clear();
        // Barrier against an in-flight owner bind or registration install.
        lock(resourceGate){}
        long deadline=Environment.TickCount64+500;
        bool serverClean=serverRegistration==null||serverRegistration.ConfirmRetirement(deadline,drained);
        bool revokeClean=revokeRegistration==null||revokeRegistration.ConfirmRetirement(deadline,drained);
        bool ipcClean=ipcDrained.Wait(Core.RegisteredOneShot.Remaining(deadline));
        if(serverClean&&revokeClean&&ipcClean){server?.Dispose();revoked?.Dispose();}else Core.RegisteredOneShot.Quarantine(this);
        changed?.Dispose();
        // Deliberately do not dispose processGuard. Process exit is the proof.
    }
}