using System;
using System.Runtime.InteropServices;
using System.Threading;
using Microsoft.UI.Dispatching;
using Microsoft.Win32.SafeHandles;
using TouchAssistant.Services;

namespace TouchAssistant.Native;

// Demand-scoped adapter for the same native GameInputSource used by Core.
// Preserve every queued button/release sample rather than only latest state.
internal sealed class ControllerEventBridge:IDisposable{
    const string Dll="TouchToysWinUIBridge.dll";
    [StructLayout(LayoutKind.Sequential)]
    internal struct Sample{
        internal uint Slot,Connected;
        internal ushort Buttons;
        internal byte LeftTrigger,RightTrigger;
        internal short LX,LY,RX,RY;
    }
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport(Dll,ExactSpelling=true)]static extern int TT_ControllerStartV1(out nint wake);
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport(Dll,ExactSpelling=true)]static extern int TT_ControllerTakeV1(out Sample sample);
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport(Dll,ExactSpelling=true)]static extern int TT_ControllerContinueV1();
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport(Dll,ExactSpelling=true)]static extern int TT_ControllerStopV1();
    sealed class FrameWait:WaitHandle{internal FrameWait(nint handle){SafeWaitHandle=new SafeWaitHandle(handle,true);}}
    readonly DispatcherQueue queue;
    readonly Action<Sample> feed;
    readonly Action failed;
    FrameWait? wake;
    RegisteredWaitHandle? registration;
    ManualResetEvent? waitRetirement;
    int queued,disposed;
    internal bool Confirmed{get;private set;}=true;
    static bool unavailable,faulted;
    static ControllerEventBridge? quarantined;
    static bool EventAcceptanceEnabled {
        get {
#if GAMEINPUT_EVENT_ACCEPTANCE
            return true;
#else
            return false;
#endif
        }
    }
    private ControllerEventBridge(DispatcherQueue queue,Action<Sample> feed,Action failed){this.queue=queue;this.feed=feed;this.failed=failed;}
    internal static ControllerEventBridge? Start(DispatcherQueue queue,Action<Sample> feed,Action failed,out bool safeFallback){
        safeFallback=!faulted&&quarantined==null;
        // Keep the original XInput path as the normal default until the
        // physical GameInput runtime and binding parity are accepted.
        if(!EventAcceptanceEnabled)return null;
        if(unavailable||faulted||quarantined!=null)return null;
        var session=new ControllerEventBridge(queue,feed,failed);
        try{
            int result=TT_ControllerStartV1(out nint handle);
            if(result!=1){if(result<0){faulted=true;safeFallback=false;}else unavailable=true;return null;}
            session.Confirmed=false;
            session.wake=new FrameWait(handle);
            session.registration=ThreadPool.RegisterWaitForSingleObject(session.wake,(_,_)=>session.Schedule(),null,Timeout.Infinite,false);
            return session;
        }catch(Exception e) when(e is DllNotFoundException or EntryPointNotFoundException or BadImageFormatException){
            unavailable=true;return null;
        }catch(Exception e){
            if(!session.Confirmed)session.Dispose();
            safeFallback=session.Confirmed;Diagnostics.Error(e,"GameInput.Start");return null;
        }
    }
    void Schedule(){
        if(Volatile.Read(ref disposed)!=0||Interlocked.Exchange(ref queued,1)!=0)return;
        if(!queue.TryEnqueue(()=>{
            Interlocked.Exchange(ref queued,0);
            if(Volatile.Read(ref disposed)==0)Drain();
        }))Interlocked.Exchange(ref queued,0);
    }
    void Drain(){
        try{
            for(int i=0;i<64;i++){
                int result=TT_ControllerTakeV1(out var sample);
                if(result==0)return;
                if(result!=1||sample.Slot>=4){Fail();return;}
                feed(sample);
                if(Volatile.Read(ref disposed)!=0)return;
            }
            if(TT_ControllerContinueV1()!=1)Fail();
        }catch(Exception e){Diagnostics.Error(e,"GameInput.Drain");Fail();}
    }
    void Fail(){Dispose();failed();}
    public void Dispose(){
        if(Interlocked.Exchange(ref disposed,1)!=0)return;
        bool waitClean=true,nativeClean=Confirmed;
        if(registration is {} wait){
            // Schedule never waits for the UI thread. Its callback may still
            // be in flight after Unregister(null); require actual retirement.
            waitRetirement=new ManualResetEvent(false);
            try{waitClean=wait.Unregister(waitRetirement)&&waitRetirement.WaitOne(Core.GamepadTiming.EventWaitRetirementMs);}
            catch(Exception e){waitClean=false;Diagnostics.Error(e,"GameInput.WaitStop");}
            if(waitClean){registration=null;waitRetirement.Dispose();waitRetirement=null;}
        }
        try{if(!nativeClean)nativeClean=TT_ControllerStopV1()==1;}
        catch(Exception e){Diagnostics.Error(e,"GameInput.Stop");}
        if(waitClean){wake?.Dispose();wake=null;}
        // On uncertain retirement, retain the wait objects rather than close
        // the signal under a potentially executing callback. No fallback.
        Confirmed=waitClean&&nativeClean;
        if(!waitClean)quarantined=this;
        if(!Confirmed)faulted=true;
    }
}