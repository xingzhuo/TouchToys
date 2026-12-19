using System.Runtime.InteropServices;
using TouchAssistant.Services;
using TouchAssistant.Core;

int checks=0;
void Check(bool ok,string reason){if(!ok)throw new InvalidOperationException(reason);checks++;}
const string shippedFamily="8CA9F71E.TouchToys_pjecw6hemym0y";
Check(FormalPackageIdentity.Matches(shippedFamily),"embedded release family is exact");
Check(!FormalPackageIdentity.Matches(null)&&!FormalPackageIdentity.Matches("")&&
    !FormalPackageIdentity.Matches(shippedFamily.ToLowerInvariant())&&
    !FormalPackageIdentity.Matches("8CA9F71E.TouchToys.SupervisorFunctionalTest_pjecw6hemym0y"),"unknown, differently cased and isolated identities are rejected");
int totalWait=0,waits=0;
for(int i=0;i<10;i++){
    int delay=OriginalHostArguments.StartupAdmissionDelay(i);
    if(delay>0)waits++;
    totalWait+=delay;
}
Check(waits==6&&totalWait==60000&&OriginalHostArguments.StartupAdmissionDelay(-1)==0,"startup retries finite and bounded");
Check(OriginalHostArguments.IsStartup(new[]{OriginalHostArguments.StartupFlag})&&
    !OriginalHostArguments.IsStartupBrokerReentry(new[]{OriginalHostArguments.StartupFlag}),"StartupTask flag is distinct from broker reentry");
var reentry=new[]{OriginalHostArguments.StartupBrokerReentryFlag};
Check(OriginalHostArguments.IsStartup(reentry)&&OriginalHostArguments.IsStartupBrokerReentry(reentry)&&
    OriginalHostArguments.IsOrdinaryActivation(reentry,null,OriginalHostArguments.StartupBrokerReentryFlag),"broker reentry quiet and identifiable");
Check(!OriginalHostArguments.CanShowStartupAvailability(reentry,null,"",true),"broker startup never opens Settings");
Check(!OriginalHostArguments.IsStartup(new[]{OriginalHostArguments.StartupBrokerReentryFlag,"--settings"}),"reentry does not normalize other switches");
var ordinary=Array.Empty<string>();
Check(StartupResidentReclaim.CanAttempt(ordinary,null,"",true,false),"manual ordinary activation");
Check(StartupResidentReclaim.CanAttempt(new[]{"--settings"},null,"",true,false),"explicit Settings activation");
Check(!StartupResidentReclaim.CanAttempt(new[]{"--startup"},null,"",true,false),"startup switch excluded");
Check(!StartupResidentReclaim.CanAttempt(ordinary,null,"",false,false),"automatic activation excluded");
Check(!StartupResidentReclaim.CanAttempt(ordinary,null,"",true,true),"supervisor/managed Core handoff excluded");
Check(!StartupResidentReclaim.CanAttempt(ordinary,"touchtoys://native-settings","",true,false),"protocol excluded");
Check(!StartupResidentReclaim.CanAttempt(ordinary,null,"--unknown",true,false),"uncertain WinUI args excluded");
Check(!StartupResidentReclaim.CanAttempt(new[]{"--smoke-test"},null,"",true,false),"test route excluded");
Check(!StartupResidentReclaim.CanAttempt(new[]{"--elevated-restart"},null,"",true,false),"elevation recovery excluded");
using var mutex=new Mutex(false,@"Local\TouchToys.ReclaimFixture."+Guid.NewGuid().ToString("N"));
using var held=new ManualResetEventSlim();
using var leave=new ManualResetEventSlim();
uint ownerThread=0;
var thread=new Thread(()=>{mutex.WaitOne();ownerThread=NativeFixture.GetCurrentThreadId();held.Set();leave.Wait();});
thread.IsBackground=true;thread.Start();
try{
    Check(held.Wait(TimeSpan.FromSeconds(5)),"isolated owner holding mutex");
    Check(StartupResidentReclaim.TryReadOwner(mutex.SafeWaitHandle,out var owner)&&
        owner.Process==Environment.ProcessId&&owner.Thread==(nint)ownerThread,"kernel identifies exact owner PID and TID");
    Check(!mutex.WaitOne(0),"foreign thread owner prevents a second admission");
}finally{leave.Set();thread.Join();}
bool abandoned=false;
try{mutex.WaitOne(0);}catch(AbandonedMutexException){abandoned=true;}
finally{mutex.ReleaseMutex();}
Check(abandoned,"abandoned owner's mutex can be acquired, without terminating a process");
bool forwarded=false;
Check(!StartupResidentReclaim.TryReclaim(()=>forwarded=true)&&!forwarded,"unpackaged process cannot enter reclaim");
Console.WriteLine($"PASS {checks} startup reclaim and abandoned ownership fixture checks.");
static class NativeFixture
{
    [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
}
namespace TouchAssistant.Services
{
    internal static class Diagnostics { internal static void Error(Exception error,string source)=>Console.Error.WriteLine($"{source}: {error.Message}"); }
}
