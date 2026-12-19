using System;
using System.IO;
using System.Threading;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace TouchAssistant.Native;

// Cooperative process-lifetime restart guard. The backend separately retains
// and validates the exact client process and token; names are not identity.
internal enum PresentationGuardRole { Ball, Dial, Pad, Ark, Gamepad }
internal sealed class PresentationProcessGuard : IDisposable {
    internal const string LegacyName=@"Local\TouchToys.Ball.Presentation.Guard.v1";
    internal static string RoleName(PresentationGuardRole role)=>role switch {
        PresentationGuardRole.Ball=>@"Local\TouchToys.Presentation.Ball.Guard.v2",
        PresentationGuardRole.Dial=>@"Local\TouchToys.Presentation.Dial.Guard.v2",
        PresentationGuardRole.Pad=>@"Local\TouchToys.Presentation.Pad.Guard.v2",
        PresentationGuardRole.Ark=>@"Local\TouchToys.Presentation.Ark.Guard.v2",
        PresentationGuardRole.Gamepad=>@"Local\TouchToys.Presentation.Gamepad.Guard.v2",
        _=>throw new ArgumentOutOfRangeException(nameof(role))
    };
    internal const string SharedName=@"Local\TouchToys.Presentation.SharedOnly.Guard.v2";
    private const string SharedJoinName=@"Local\TouchToys.Presentation.SharedOnly.Join.v2";
    private readonly EventWaitHandle legacy,role;
    private readonly EventWaitHandle? shared;
    internal readonly record struct SharedProof(ulong Legacy,ulong Mode,ulong Role);
    internal SharedProof Proof{
        get{
            if(shared==null)throw new InvalidOperationException("Not a shared-only guard.");
            return new((ulong)legacy.SafeWaitHandle.DangerousGetHandle().ToInt64(),
                (ulong)shared.SafeWaitHandle.DangerousGetHandle().ToInt64(),
                (ulong)role.SafeWaitHandle.DangerousGetHandle().ToInt64());
        }
    }
    private PresentationProcessGuard(EventWaitHandle legacy,EventWaitHandle role,EventWaitHandle? shared=null){
        this.legacy=legacy;this.role=role;this.shared=shared;
    }
    internal static PresentationProcessGuard Acquire(PresentationGuardRole component,string suffix=""){
        var name=RoleName(component)+suffix;
        var old=new EventWaitHandle(false,EventResetMode.ManualReset,LegacyName+suffix,out bool created);
        if(!created){old.Dispose();throw new IOException("Another presentation host is still present.");}
        try{
            if(Exists(SharedName+suffix))throw new IOException("Shared presentation guard is still present.");
            var current=new EventWaitHandle(false,EventResetMode.ManualReset,name,out created);
            if(!created){current.Dispose();throw new IOException("The component presentation host is still present.");}
            return new(old,current);
        }catch{old.Dispose();throw;}
    }
    // Explicit shared-only protocol. Every participant retains the SAME legacy
    // sentinel for backwards restart protection. Old exclusive clients cannot
    // join; only the matching shared-mode event permits opening the sentinel.
    // The join mutex is held only during creation, never during presentation.
    internal static PresentationProcessGuard AcquireShared(PresentationGuardRole component,string suffix=""){
        var name=RoleName(component)+suffix;
        using var gate=new Mutex(false,SharedJoinName+suffix);
        bool entered=false;
        EventWaitHandle? old=null,mode=null,current=null;
        try{
            try{entered=gate.WaitOne(1000);}catch(AbandonedMutexException){entered=true;throw new IOException("Unconfirmed shared guard transition.");}
            if(!entered)throw new IOException("Shared guard transition busy.");
            old=new EventWaitHandle(false,EventResetMode.ManualReset,LegacyName+suffix,out bool legacyCreated);
            if(legacyCreated){
                mode=new EventWaitHandle(false,EventResetMode.ManualReset,SharedName+suffix,out bool modeCreated);
                if(!modeCreated)throw new IOException("Incomplete presentation guard.");
            }else{
                // Never create a shared marker over a legacy-only owner.
                try{mode=EventWaitHandle.OpenExisting(SharedName+suffix);}
                catch(WaitHandleCannotBeOpenedException){throw new IOException("Exclusive presentation guard.");}
            }
            current=new EventWaitHandle(false,EventResetMode.ManualReset,name,out bool roleCreated);
            if(!roleCreated)throw new IOException("The component presentation host is still present.");
            var result=new PresentationProcessGuard(old,current,mode);
            old=null;mode=null;current=null;return result;
        }finally{
            current?.Dispose();mode?.Dispose();old?.Dispose();
            if(entered)gate.ReleaseMutex();
        }
    }
    // Observer checks all roles, including a role guard without a v1 guard.
    // Access denied or unexpected failures must not be interpreted as absence.
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)]
    private static extern SafeWaitHandle OpenEvent(uint access,bool inherit,string name);
    internal static bool Exists(string name){
        using var guard=OpenEvent(0x00100000,false,name);
        return !guard.IsInvalid||Marshal.GetLastWin32Error()!=2; // ERROR_FILE_NOT_FOUND only
    }
    internal static bool AnyExists(string suffix=""){
        if(Exists(LegacyName+suffix)||Exists(SharedName+suffix))return true;
        foreach(var component in Enum.GetValues<PresentationGuardRole>())
            if(Exists(RoleName(component)+suffix))return true;
        return false;
    }
    // Used only before acquisition succeeds or by isolated test fixtures.
    // Production session deliberately roots the successful pair until exit.
    public void Dispose(){role.Dispose();shared?.Dispose();legacy.Dispose();}
}
