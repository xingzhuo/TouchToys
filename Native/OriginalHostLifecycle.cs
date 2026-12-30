using System;
using System.Runtime.InteropServices;
using System.Threading;
using Microsoft.UI.Dispatching;
using Microsoft.Win32.SafeHandles;
using TouchAssistant.Core;
using TouchAssistant.Services;
namespace TouchAssistant.Native;

// Only a native-authorized protected pair can take this path. Handles are
// duplicated from the same-user parent and remain process-lifetime references.
internal sealed class OriginalHostLifecycle {
    internal const string CoreFallbackHostEventName = @"Local\TouchToys.Core.FallbackHost.v1";
    internal static bool IsCoreFallbackRequested(){
        try{
            using var signal=EventWaitHandle.OpenExisting(CoreFallbackHostEventName);
            return signal.WaitOne(0);
        }catch(WaitHandleCannotBeOpenedException){return false;}
        catch(Exception error){Diagnostics.Error(error,"Core.FallbackSignalProbe");return false;}
    }
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]
    private static extern int TT_OriginalHostAuthorizeV2(nint stop,nint ready,nint clean,nint owner,nint exitRequest);
#if SUPERVISOR_FUNCTIONAL_TEST
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]
    private static extern int TT_OriginalHostFunctionalTestIdentityV1();
    internal static bool ConfirmFunctionalTestIdentity(){
        try{return TT_OriginalHostFunctionalTestIdentityV1()==1;}
        catch(Exception error){Diagnostics.Error(error,"OriginalHost.FunctionalTestIdentity");return false;}
    }
#endif
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]
    private static extern int TT_AuthorizeDetachedResidentV2(nint stop,nint ready,nint clean,nint owner,int automaticTablet);
    internal static bool AuthorizeDetached(string[] args,out bool openSettings,out bool manualWake){
        if(!OriginalHostArguments.TryParseDetached(args,out var h,out openSettings,out manualWake))return false;
        try{return TT_AuthorizeDetachedResidentV2(h[0],h[1],h[2],h[3],Array.IndexOf(args,OriginalHostArguments.EnteredTabletModeFlag)>=0?1:0)==1;}
        catch(Exception error){Diagnostics.Error(error,"OriginalHost.DetachedAuthorize");return false;}
        finally{foreach(var handle in h)if(handle!=0)CloseHandle(handle);}
    }
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]
    private static extern int TT_ReleaseDetachedAdmissionV1();
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]
    private static extern int TT_ResidentPreExitReadbackV1();
    internal static bool ReleaseDetachedAdmission(){
        try{return TT_ReleaseDetachedAdmissionV1()==1;}
        catch(Exception e){Diagnostics.Error(e,"OriginalHost.DetachedAdmission");return false;}
    }
    internal static bool ConfirmPreExitReadback(){
        try{return TT_ResidentPreExitReadbackV1()==1;}
        catch(Exception e){Diagnostics.Error(e,"OriginalHost.PreExitReadback");return false;}
    }
    internal enum RecoveryResult { Recovered=0,NoRecord=1,InvalidRecord=2,Ready=3,OwnerPresent=4,RestorePending=5,ArchiveFailed=6,ProviderDisabled=7 }
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]
    private static extern int TT_RecoverResidentExitV1(int complete);
    internal static RecoveryResult RecoverResidentExit(bool complete){
        try{return (RecoveryResult)TT_RecoverResidentExitV1(complete?1:0);}
        catch(Exception error){Diagnostics.Error(error,"OriginalHost.Recovery");return RecoveryResult.ArchiveFailed;}
    }
    internal enum ActivationResult { Legacy=0,LaunchRequested=1,ExistingResident=2,Dormant=3,Starting=4,Active=5,Stopping=6,Blocked=7,Rejected=8,ResidentApproved=9,RecoveryOnly=10,FallbackResidentApproved=11,StartupWait=12,OrdinaryResidentOnSettingsClose=13,RecoveryResidentApproved=14 }
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]
    private static extern int TT_OriginalHostActivateV1();
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]private static extern int TT_OriginalHostActivateV2(int wake);
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]private static extern int TT_OriginalHostActivateStartupV1(int canPause,int brokerBootHost);
    internal static ActivationResult ActivateStartup(bool canPause,bool brokerBootHost){
#if ORIGINAL_HOST_ROUTING
        try{
            int result=TT_OriginalHostActivateStartupV1(canPause?1:0,brokerBootHost?1:0);
            return result is >=0 and <=(int)ActivationResult.RecoveryResidentApproved?(ActivationResult)result:ActivationResult.Rejected;
        }catch(EntryPointNotFoundException){return ActivateOrdinary();}
        catch(Exception error){Diagnostics.Error(error,"OriginalHost.BootActivation");return ActivationResult.Rejected;}
#else
        return ActivationResult.Legacy;
#endif
    }
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]private static extern int TT_ValidateManualCoreRequestV1(nint sender,nint packet);
    internal static bool AcceptManualCoreRequest(nint sender,nint packet){try{return TT_ValidateManualCoreRequestV1(sender,packet)==1;}catch(Exception e){Diagnostics.Error(e,"OriginalHost.ManualCoreRequest");return false;}}
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]private static extern int TT_ManageDormantCoreV1(int action);
    internal static bool ManageDormantCore(bool disableTabletMode){
        try{return TT_ManageDormantCoreV1(disableTabletMode?3:4)==1;}
        catch(Exception error){Diagnostics.Error(error,"OriginalHost.DormantManagement");return false;}
    }
    internal static ActivationResult ActivateOrdinary(int wake=0){
#if ORIGINAL_HOST_ROUTING
        try{
            int result=wake==0?TT_OriginalHostActivateV1():TT_OriginalHostActivateV2(wake);
            return (result is >=0 and <=(int)ActivationResult.FallbackResidentApproved||result==(int)ActivationResult.RecoveryResidentApproved)?(ActivationResult)result:ActivationResult.Rejected;
        }catch(Exception error){Diagnostics.Error(error,"OriginalHost.Activation");return ActivationResult.Rejected;}
#else
        return ActivationResult.Legacy;
#endif
    }
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]private static extern int TT_PrepareResidentHandoffV2(int manual);
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]private static extern int TT_CancelResidentHandoffV1();
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]private static extern int TT_CompleteResidentHandoffV1();
    internal enum HandoffPrepareResult { Rejected=0,Prepared=1,PendingExit=2 }
    internal static HandoffPrepareResult PrepareResidentHandoff(bool manual=false){
        try{return TT_PrepareResidentHandoffV2(manual?1:0) switch{1=>HandoffPrepareResult.Prepared,2=>HandoffPrepareResult.PendingExit,_=>HandoffPrepareResult.Rejected};}
        catch(Exception error){Diagnostics.Error(error,"OriginalHost.HandoffPrepare");return HandoffPrepareResult.Rejected;}
    }
    internal static bool CancelResidentHandoff(){
        try{return TT_CancelResidentHandoffV1()==1;}catch(Exception error){Diagnostics.Error(error,"OriginalHost.HandoffCancel");return false;}
    }
    internal static bool CompleteResidentHandoff(HostExitEvidence evidence){
        if(!evidence.Confirmed||RegisteredOneShot.RetirementFault)return false;
        try{return TT_CompleteResidentHandoffV1()==1;}catch(Exception error){Diagnostics.Error(error,"OriginalHost.HandoffComplete");return false;}
    }
    [DllImport("kernel32",SetLastError=true)]private static extern bool SetEvent(nint value);
    [DllImport("kernel32",SetLastError=true)]private static extern bool CloseHandle(nint value);
    private sealed class PeerWait:WaitHandle{
        internal PeerWait(nint handle){SafeWaitHandle=new SafeWaitHandle(handle,false);}
    }
    private readonly PeerWait stop,owner;
    private readonly nint ready,clean,exitRequest;
    private readonly SafeWaitHandle? reservationLease;
    private RegisteredOneShot? stopRegistration,ownerRegistration;
    private readonly AsyncWorkLifetime callbacks=new();
    private int requested,ownerLost;
    private bool retired,retireAttempted;
    private OriginalHostLifecycle(nint[] h,nint reservation=0){stop=new(h[0]);ready=h[1];clean=h[2];owner=new(h[3]);exitRequest=h[4];if(reservation!=0)reservationLease=new SafeWaitHandle(reservation,true);}
    internal static OriginalHostLifecycle? Authorize(string[] args){
        if(!OriginalHostArguments.TryParse(args,out var h,out var reservation))return null;
        try{
            if(TT_OriginalHostAuthorizeV2(h[0],h[1],h[2],h[3],h[4])==1)return new(h,reservation);
        }catch(Exception error){Diagnostics.Error(error,"OriginalHost.Authorize");}
        foreach(var handle in h)if(handle!=0)CloseHandle(handle);
        if(reservation!=0)CloseHandle(reservation);
        return null;
    }
#if HYBRID_ACCEPTANCE_ONLY
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)]
    private static extern int TT_OriginalHostAuthorizeAcceptanceV1(nint stop,nint ready,nint clean,nint owner,nint exitRequest);
    internal static OriginalHostLifecycle? AuthorizeAcceptance(string[] args){
        if(!OriginalHostArguments.TryParse(args,out var h))return null;
        try{return TT_OriginalHostAuthorizeAcceptanceV1(h[0],h[1],h[2],h[3],h[4])==1?new(h):null;}
        catch(Exception error){Diagnostics.Error(error,"OriginalHost.AcceptanceAuthorize");return null;}
    }
#endif
    internal bool CanStart{get{GC.KeepAlive(reservationLease);return !callbacks.Closed&&Volatile.Read(ref requested)==0&&!owner.WaitOne(0)&&!stop.WaitOne(0);}}
    internal bool Arm(DispatcherQueue queue,Action shutdown){
        void Request(bool lost){
            try{
                if(lost)Interlocked.Exchange(ref ownerLost,1);
                if(Interlocked.Exchange(ref requested,1)==0&&!queue.TryEnqueue(()=>shutdown())){
                    RegisteredOneShot.RecordFault();Diagnostics.State("OriginalHost.StopDispatch","Unconfirmed");
                }
            }catch(Exception error){RegisteredOneShot.RecordFault();Diagnostics.Error(error,"OriginalHost.StopDispatch");}
        }
        try{
            if(!CanStart||ownerRegistration!=null||stopRegistration!=null)return false;
            ownerRegistration=new RegisteredOneShot(owner,callbacks,()=>Request(true));
            stopRegistration=new RegisteredOneShot(stop,callbacks,()=>Request(false));
            return CanStart;
        }catch(Exception error){RegisteredOneShot.RecordFault();Diagnostics.Error(error,"OriginalHost.Arm");return false;}
    }
    internal bool SignalReady()=>CanStart&&SetEvent(ready);
    // Explicit user intent is not a clean ACK or a substitute for Core stop.
    internal bool RequestExit()=>!owner.WaitOne(0)&&SetEvent(exitRequest);
    internal bool StopForHostExit(){
        if(retireAttempted)return retired;
        retireAttempted=true;
        var drained=callbacks.Close();
        try{
            long deadline=Environment.TickCount64+1000;
            bool stopClean=stopRegistration==null||stopRegistration.ConfirmRetirement(deadline,drained);
            bool ownerClean=ownerRegistration==null||ownerRegistration.ConfirmRetirement(deadline,drained);
            retired=stopClean&&ownerClean&&drained.Wait(RegisteredOneShot.Remaining(deadline));
            if(retired){stopRegistration=null;ownerRegistration=null;}
            else RegisteredOneShot.Quarantine(this);
            return retired;
        }catch(Exception error){RegisteredOneShot.Quarantine(this);Diagnostics.Error(error,"OriginalHost.WaitRetire");return false;}
    }
    internal bool Acknowledge(HostExitEvidence evidence){
        // No success on unsolicited exit, owner death or missing evidence.
        return evidence.Confirmed&&retired&&!RegisteredOneShot.RetirementFault&&Volatile.Read(ref ownerLost)==0&&
            stop.WaitOne(0)&&!owner.WaitOne(0)&&SetEvent(clean);
    }
}
