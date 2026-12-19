using System.IO.Pipes;
using System.Text.Json;
using TouchAssistant.Native;
using static BallAcceptanceObserver;

// Read-only, three-phase evidence for the original Dial presentation lease.
internal static class DialAcceptanceObserver {
    private const string NativeTitle="TouchToys Native Dial";
    private const string ManagedClass="TouchToys.VirtualDial.";
    private const string Controller="TouchToys Native TEST - Leased Dial presentation";
    private static readonly JsonSerializerOptions Json=new(){WriteIndented=true};
    internal sealed record DialEvidence(string Phase,DateTime CapturedUtc,Identity Native,Identity? Host,
        string OriginalHash,string IsolatedHash,bool Guard,NativeSettingsClient.DialPresentationSnapshot State,
        Surface[] Windows,string[] Failures,GlassEvidence? Glass=null,SharedEvidence? Shared=null);
    private static NativeSettingsClient.BallPresentationSnapshot Common(NativeSettingsClient.DialPresentationSnapshot s)=>
        new(s.X,s.Y,s.Enabled,s.Visible,s.MenuOpen,s.Leased);
    private static Evidence? Common(DialEvidence? e)=>e==null?null:new(e.Phase,e.CapturedUtc,e.Native,e.Host,e.OriginalHash,e.IsolatedHash,e.Guard,Common(e.State),e.Windows,e.Failures,e.Glass,e.Shared);
    internal static string[] ValidateDial(string phase,Identity native,Identity? host,string original,string isolated,bool guard,
        NativeSettingsClient.DialPresentationSnapshot state,Surface[] windows,DialEvidence? previous,bool previousHostExited){
        // Hidden is an independent read-only observation for center button tests.
        // It is deliberately not valid as the previous phase of a presentation lease.
        var basePhase=phase is "glass" or "shared"?"leased":phase is "glass-post" or "shared-post"?"post":phase;
        var failures=phase=="hidden"?new List<string>():Validate(basePhase,native,host,original,isolated,guard,Common(state),windows,Common(previous?.Phase.StartsWith("shared",StringComparison.Ordinal)==true?previous with{Phase="glass"+previous.Phase.Substring(6)}:previous),previousHostExited,NativeTitle,ManagedClass,Controller).ToList();
        if(phase=="hidden"){
            if(state.Enabled||state.Visible||state.MenuOpen||state.Leased)failures.Add("Native Dial is not disabled and idle.");
            var surfaces=windows.Where(w=>w.Pid==native.Pid&&w.Title==NativeTitle&&w.Class=="TouchToys.Native.Overlay").ToArray();
            if(surfaces.Length!=1||surfaces[0].Visible)failures.Add("Expected one hidden native Dial HWND.");
            if(guard||host!=null||windows.Length!=1)failures.Add("Presentation window or guard remains.");
            if(original=="MISSING"||isolated=="MISSING")failures.Add("Configuration files must exist.");
        }
        if(previous!=null){
            var prior=previous.Windows.Where(w=>w.Pid==native.Pid&&w.Title==NativeTitle).Select(w=>w.Hwnd);
            var current=windows.Where(w=>w.Pid==native.Pid&&w.Title==NativeTitle).Select(w=>w.Hwnd);
            if(!prior.SequenceEqual(current))failures.Add("Native Dial HWND identity changed.");
        }
        return failures.ToArray();
    }
    internal static string[] ValidateDialGlass(string phase,Identity? host,GlassEvidence? current,DialEvidence? previous){
        var errors=new List<string>();
        void Need(bool value,string message){if(!value)errors.Add(message);}
        if(current==null)return ["Dial glass observation unavailable."];
        if(phase=="glass"){
            Need(host!=null&&current.Reservation.OwnerPid==(uint)host.Pid&&current.Reservation.Live&&current.Reservation.NativeQuiescent,"Exact live Dial capture reservation missing.");
            Need(current.CaptureClaim&&current.ManagedHwnd!=null&&current.FirstPresented&&current.Generation>0&&!current.Layered&&current.Region&&current.Excluded&&current.Width>0&&current.Height>0,"Dial glass present, nonlayered geometry or capture exclusion missing.");
            Need(current.WheelPhase==0,"Unexpected Ball wheel marker.");
        }else if(phase=="glass-post"){
            Need(previous?.Phase=="glass"&&previous.Failures.Length==0&&previous.Glass?.FirstPresented==true,"Prior successful Dial glass evidence missing.");
            Need(current.Reservation.OwnerPid==0&&!current.Reservation.Live&&current.ManagedHwnd==null&&!current.FirstPresented,"Dial glass reservation or HWND remains.");
        }
        return errors.ToArray();
    }
    // One explicit layout-only runtime Show, not a gesture, never a toggle.
    // Isolate the managed Center lifecycle from the native Dial visibility gate.
    internal static async Task<int> ShowAsync(string[] args){
        if(args.Length!=3||!int.TryParse(args[1],out int pid)||pid<=0||!Path.IsPathFullyQualified(args[2])){
            Console.Error.WriteLine("--show-dial-acceptance <native-pid> <exact-installed-native-exe>");return 2;
        }
        try{
            var owner=ProcessIdentity(pid);
            var expected=Path.GetFullPath(args[2]);
            var programFiles=Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
            var windowsApps=Path.Combine(programFiles,"WindowsApps")+Path.DirectorySeparatorChar;
            if(!expected.StartsWith(windowsApps,StringComparison.OrdinalIgnoreCase)||
                !Path.GetFileName(Path.GetDirectoryName(expected))!.StartsWith("8CA9F71E.TouchToys.NativeAcceptance_0.8.54.79_",StringComparison.OrdinalIgnoreCase)||
                !string.Equals(Path.GetFileName(expected),"TouchToysNativeManual.exe",StringComparison.OrdinalIgnoreCase)||
                !string.Equals(owner.Image,expected,StringComparison.OrdinalIgnoreCase))
                throw new IOException("Unexpected acceptance owner image.");
            var local=Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            var original=Path.Combine(local,"TouchAssistant","settings.json");
            var isolated=Path.Combine(local,"TouchToysNativeDev","ManualTest","settings.json");
            string originalHash=HashFile(original),isolatedHash=HashFile(isolated);
            if(originalHash=="MISSING"||isolatedHash=="MISSING"||GuardExists())throw new IOException("Configuration or presentation guard precondition failed.");
            var client=new NativeSettingsClient(".ManualNativeTest");
            void Verify(NamedPipeClientStream pipe){
                VerifyPipeOwner(pipe,pid);
                if(!Same(owner,ProcessIdentity(pid)))throw new IOException("Native owner changed.");
            }
            var before=await client.QueryDialPresentationAsync(Verify);
            if(before.Leased||before.MenuOpen||before.Enabled||before.Visible)throw new IOException("Expected disabled idle native Dial; do not toggle or disturb it.");
            if(GuardExists())throw new IOException("Presentation guard appeared.");
            var ack=await client.DialStateAsync(true,Verify);
            var after=await client.QueryDialPresentationAsync(Verify);
            bool unchanged=HashFile(original)==originalHash&&HashFile(isolated)==isolatedHash;
            var result=new{Owner=owner,Before=before,Ack=ack,After=after,SettingsUnchanged=unchanged,Guard=GuardExists()};
            Console.WriteLine(JsonSerializer.Serialize(result,Json));
            return ack==3&&after.Enabled&&after.Visible&&!after.Leased&&!after.MenuOpen&&unchanged&&!GuardExists()?0:1;
        }catch(Exception error){Console.Error.WriteLine("Show diagnostic failed: "+error.Message);return 2;}
    }
    internal static async Task<int> RunAsync(string[] args){
        if(args.Length==2&&args[1]=="--help"){
            Console.WriteLine("--observe-dial hidden <native-pid> | --observe-dial pre <native-pid> | --observe-dial leased <native-pid> <pre.json> | --observe-dial post <native-pid> <leased.json> | --observe-dial glass <native-pid> <pre.json> | --observe-dial glass-post <native-pid> <glass.json> | --observe-dial shared <native-pid> <pre.json> | --observe-dial shared-post <native-pid> <shared.json>");
            return 0;
        }
        if(args.Length is <3 or >4||args[1] is not ("hidden" or "pre" or "leased" or "post" or "glass" or "glass-post" or "shared" or "shared-post")||!int.TryParse(args[2],out int nativePid)||nativePid<=0||(args[1] is "pre" or "hidden"?args.Length!=3:args.Length!=4)){
            Console.Error.WriteLine("Invalid observation arguments; use --observe-dial --help.");return 2;
        }
        try{
            string phase=args[1];
            DialEvidence? previous=args.Length==4?JsonSerializer.Deserialize<DialEvidence>(File.ReadAllText(args[3]),Json):null;
            var native=ProcessIdentity(nativePid);
            var local=Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            var originalPath=Path.Combine(local,"TouchAssistant","settings.json");
            var isolatedPath=Path.Combine(local,"TouchToysNativeDev","ManualTest","settings.json");
            var original=HashFile(originalPath);var isolated=HashFile(isolatedPath);
            var client=new NativeSettingsClient(".ManualNativeTest");
            void VerifyPipe(NamedPipeClientStream pipe)=>VerifyPipeOwner(pipe,nativePid);
            var state=await client.QueryDialPresentationAsync(VerifyPipe);
            var windows=Windows(nativePid,NativeTitle,ManagedClass,Controller);
            var managed=windows.Where(w=>w.Class.StartsWith(ManagedClass,StringComparison.Ordinal)).Select(w=>w.Pid).Distinct().ToArray();
            Identity? host=managed.Length==1?ProcessIdentity(managed[0]):null;
            var guard=GuardExists();
            var later=await client.QueryDialPresentationAsync(VerifyPipe);
            var failures=ValidateDial(phase,native,host,original,isolated,guard,state,windows,previous,previous?.Host!=null&&Exited(previous.Host)).ToList();
            if(later!=state||!Same(native,ProcessIdentity(nativePid))||GuardExists()!=guard||
                !windows.SequenceEqual(Windows(nativePid,NativeTitle,ManagedClass,Controller))||
                (host!=null&&!Same(host,ProcessIdentity(host.Pid)))||HashFile(originalPath)!=original||HashFile(isolatedPath)!=isolated)
                failures.Add("State changed during sample; repeat after the component becomes idle.");
            GlassEvidence? glass=null;SharedEvidence? shared=null;
            if(phase is "glass" or "glass-post"){
                glass=ReadGlass(await client.ObserveBallGlassAsync(VerifyPipe,dial:true),windows,dial:true);
                failures.AddRange(ValidateDialGlass(phase,host,glass,previous));
                var repeated=ReadGlass(await client.ObserveBallGlassAsync(VerifyPipe,dial:true),Windows(nativePid,NativeTitle,ManagedClass,Controller),dial:true);
                if(repeated!=glass)failures.Add("Dial glass state changed during sample.");
            }
            if(phase is "shared" or "shared-post"){
                glass=ReadGlass(await client.ObserveBallGlassAsync(VerifyPipe,dial:true),windows,dial:true);
                shared=ReadShared(await client.ObserveRoleSharedBackdropAsync(NativeSettingsClient.SharedObservationRole.Dial,VerifyPipe,checked((uint)(host?.Pid??previous?.Host?.Pid??0))),glass,"Dial");
                failures.AddRange(ValidateShared(phase,host,glass,shared,Common(previous),"Dial"));
                var repeatedWindows=Windows(nativePid,NativeTitle,ManagedClass,Controller);
                var repeatedGlass=ReadGlass(await client.ObserveBallGlassAsync(VerifyPipe,dial:true),repeatedWindows,dial:true);
                var repeatedShared=ReadShared(await client.ObserveRoleSharedBackdropAsync(NativeSettingsClient.SharedObservationRole.Dial,VerifyPipe,checked((uint)(host?.Pid??previous?.Host?.Pid??0))),repeatedGlass,"Dial");
                if(repeatedGlass!=glass||repeatedShared!=shared||!windows.SequenceEqual(repeatedWindows)||
                    await client.QueryDialPresentationAsync(VerifyPipe)!=state||!Same(native,ProcessIdentity(nativePid))||
                    (host!=null&&!Same(host,ProcessIdentity(host.Pid)))||GuardExists()!=guard||HashFile(originalPath)!=original||HashFile(isolatedPath)!=isolated)
                    failures.Add("Dial shared state changed during sample.");
            }
            var report=new DialEvidence(phase,DateTime.UtcNow,native,host,original,isolated,guard,state,windows,failures.ToArray(),glass,shared);
            Console.WriteLine(JsonSerializer.Serialize(report,Json));
            return failures.Count==0?0:1;
        }catch(Exception error){Console.Error.WriteLine("Observation failed: "+error.Message);return 2;}
    }
    internal static void Test(Action<bool,string> check){
        var n=new Identity(1,1,null,0,0,0,0);var h=new Identity(2,2,null,0,0,0,0);
        var native=new Surface(1,"1","TouchToys.Native.Overlay",NativeTitle,true,0,0,100,100);
        var managed=new Surface(2,"2",ManagedClass+"fixture","",true,0,0,100,100);
        var controller=new Surface(2,"3","fixture",Controller,true,0,0,100,100);
        var pre=new DialEvidence("pre",DateTime.UtcNow,n,null,"A","B",false,new(50,50,true,true,false,2,false),[native],[]);
        var leased=new DialEvidence("leased",DateTime.UtcNow,n,h,"A","B",true,new(50,50,true,false,false,2,true),[native with{Visible=false},managed,controller],[]);
        var hidden=pre.State with{Enabled=false,Visible=false};
        var hiddenWindows=new[]{native with{Visible=false}};
        check(ValidateDial("hidden",n,null,"A","B",false,hidden,hiddenWindows,null,false).Length==0,"center observer proves disabled native Dial");
        check(ValidateDial("hidden",n,null,"A","B",false,hidden,pre.Windows,null,false).Length>0,"center observer rejects visible HWND with disabled state");
        check(ValidateDial("hidden",n,null,"A","B",true,hidden,hiddenWindows,null,false).Length>0,"center observer rejects outstanding presentation guard");
        check(ValidateDial("hidden",n,null,"A","MISSING",false,hidden,hiddenWindows,null,false).Length>0,"center observer rejects missing configuration evidence");
        check(ValidateDial("hidden",n,h,"A","B",false,hidden,[native with{Visible=false},managed,controller],null,false).Length>0,"center observer rejects duplicate presentation host");
        check(ValidateDial("pre",n,null,"A","B",false,pre.State,pre.Windows,null,false).Length==0,"dial observer pre conditions");
        check(ValidateDial("leased",n,h,"A","B",true,leased.State,leased.Windows,pre,false).Length==0,"dial observer exclusive visibility conditions");
        check(ValidateDial("leased",n,h,"A","B",true,leased.State with{Leased=false},leased.Windows,pre,false).Length>0,"dial observer rejects hidden native without actual lease");
        check(ValidateDial("leased",n,h,"A","B",true,leased.State,[native,managed,controller],pre,false).Length>0,"dial observer rejects dual visible surfaces");
        check(ValidateDial("post",n,null,"A","B",false,pre.State,pre.Windows,leased,true).Length==0,"dial observer restored after prior process exit");
        check(ValidateDial("post",n,null,"A","B",false,pre.State,[native with{Hwnd="4"}],leased,true).Length>0,"dial observer rejects changed native HWND");
        check(ValidateDial("post",n,null,"A","changed",false,pre.State,pre.Windows,leased,false).Length>=2,"dial observer detects config mutation and missing exit proof");
        var glass=new GlassEvidence(new(2,true,true),true,"2",true,false,true,true,1,0,164,164);
        var evidence=leased with{Phase="glass",Glass=glass};
        check(ValidateDial("glass",n,h,"A","B",true,leased.State,leased.Windows,pre,false).Length==0&&ValidateDialGlass("glass",h,glass,pre).Length==0,"Dial glass verifies reservation and first frame");
        check(ValidateDialGlass("glass",h,glass with{Reservation=new(3,true,true)},pre).Length>0,"Dial glass rejects wrong owner");
        check(ValidateDialGlass("glass",h,glass with{Layered=true},pre).Length>0,"Dial glass rejects layered fallback");
        check(ValidateDialGlass("glass",h,glass with{FirstPresented=false},pre).Length>0,"Dial glass rejects missing first frame");
        check(ValidateDialGlass("glass",h,glass with{WheelPhase=1},pre).Length>0,"Dial glass rejects Ball wheel evidence");
        var released=new GlassEvidence(new(0,false,false),true,null,false,false,false,false);
        check(ValidateDial("glass-post",n,null,"A","B",false,pre.State,pre.Windows,evidence,true).Length==0&&ValidateDialGlass("glass-post",null,released,evidence).Length==0,"Dial glass post confirms restored HWND and allows native capture");
        check(ValidateDialGlass("glass-post",null,released with{Reservation=new(2,false,true)},evidence).Length>0,"Dial glass post rejects surviving reservation");
        var sharedGlass=glass with{Reservation=new(0,false,false)};
        var shared=new SharedEvidence(new(2,7,true,true,true),1,7);
        var sharedPrior=leased with{Phase="shared",Glass=sharedGlass,Shared=shared};
        check(ValidateDial("shared",n,h,"A","B",true,leased.State,leased.Windows,pre,false).Length==0&&ValidateShared("shared",h,sharedGlass,shared,Common(pre),"Dial").Length==0,"Dial shared exact backend and frame");
        check(ValidateShared("shared",h,glass,shared,Common(pre),"Dial").Length>0,"Dial shared rejects exclusive capture");
        check(ValidateShared("shared",h,sharedGlass,shared with{Presented=6},Common(pre),"Dial").Length>0,"Dial shared rejects stale generation");
        check(ValidateShared("shared",h,sharedGlass with{WheelPhase=1},shared,Common(pre),"Dial").Length>0,"Dial shared rejects Ball wheel marker");
        check(ValidateShared("shared",h,sharedGlass,shared with{Demand=shared.Demand with{OwnerPid=3}},Common(pre),"Dial").Length>0,"Dial shared rejects wrong owner");
        check(ValidateShared("shared",h,sharedGlass,shared with{Prepared=0},Common(pre),"Dial").Length>0,"Dial shared requires prepared marker");

        var noDemand=new SharedEvidence(new(0,0,false,false,false),0,0);
        check(ValidateDial("shared-post",n,null,"A","B",false,pre.State,pre.Windows,sharedPrior,true).Length==0&&ValidateShared("shared-post",null,released,noDemand,Common(sharedPrior),"Dial").Length==0,"Dial shared post exact exit and restoration");
        check(ValidateShared("shared-post",null,released,shared with{Demand=shared.Demand with{Live=false,LocalCapture=false}},Common(sharedPrior),"Dial").Length>0,"Dial shared post rejects retained demand");
    }
}
