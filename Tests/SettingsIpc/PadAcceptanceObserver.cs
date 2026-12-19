using System.IO.Pipes;
using System.Text.Json;
using TouchAssistant.Native;
using static BallAcceptanceObserver;

internal static class PadAcceptanceObserver {
    private const string NativeTitle="TouchToys Native Pad";
    private const string ManagedClass="TouchToys.Touchpad.";
    private const string Controller="TouchToys Native TEST - Leased Pad presentation";
    private static readonly JsonSerializerOptions Json=new(){WriteIndented=true};
    internal sealed record PadEvidence(string Phase,DateTime CapturedUtc,Identity Native,Identity? Host,
        string OriginalHash,string IsolatedHash,bool Guard,NativeSettingsClient.PadPresentationSnapshot State,
        Surface[] Windows,string[] Failures,GlassEvidence? Glass=null,SharedEvidence? Shared=null);
    private static NativeSettingsClient.BallPresentationSnapshot Common(NativeSettingsClient.PadPresentationSnapshot s)=>
        new(s.Geometry.X,s.Geometry.Y,s.Enabled,s.Visible,false,s.Leased);
    private static Evidence? Common(PadEvidence? e)=>e==null?null:new(e.Phase,e.CapturedUtc,e.Native,e.Host,e.OriginalHash,e.IsolatedHash,e.Guard,Common(e.State),e.Windows,e.Failures,e.Glass,e.Shared);
    internal static string[] ValidatePad(string phase,Identity native,Identity? host,string original,string isolated,bool guard,
        NativeSettingsClient.PadPresentationSnapshot state,Surface[] windows,PadEvidence? previous,bool previousHostExited){
        var basePhase=phase is "glass" or "shared"?"leased":phase is "glass-resized" or "shared-resized"?"pad-resized":phase is "glass-post" or "shared-post"?"post":phase;
        var failures=Validate(basePhase,native,host,original,isolated,guard,Common(state),windows,Common(previous?.Phase.StartsWith("shared",StringComparison.Ordinal)==true?previous with{Phase="glass"+previous.Phase.Substring(6)}:previous),previousHostExited,NativeTitle,ManagedClass,Controller).ToList();
        var surfaces=windows.Where(w=>w.Pid==native.Pid&&w.Title==NativeTitle&&w.Class=="TouchToys.Native.Overlay").ToArray();
        if(surfaces.Length!=1)failures.Add("Expected one tagged native Pad HWND.");
        if(previous!=null){
            if(previous.State.Geometry!=state.Geometry)failures.Add("Native persistent geometry changed during visual-only lease.");
            var prior=previous.Windows.Where(w=>w.Pid==native.Pid&&w.Title==NativeTitle).Select(w=>w.Hwnd);
            if(!prior.SequenceEqual(surfaces.Select(w=>w.Hwnd)))failures.Add("Native Pad HWND identity changed.");
        }
        if(basePhase is "leased" or "pad-resized"&&host!=null){
            var managed=windows.Where(w=>w.Pid==host.Pid&&w.Class.StartsWith(ManagedClass,StringComparison.Ordinal)).ToArray();
            if(managed.Length!=1||managed[0].Right<=managed[0].Left||managed[0].Bottom<=managed[0].Top)
                failures.Add("Managed Pad geometry is invalid.");
        }
        return failures.ToArray();
    }
    internal static string[] ValidatePadGlass(string phase,Identity? host,GlassEvidence? current,PadEvidence? previous){
        var failures=new List<string>();
        void Need(bool ok,string message){if(!ok)failures.Add(message);}
        if(current==null)return ["Pad glass observation unavailable."];
        if(phase=="glass-post"){
            Need(previous?.Phase is "glass" or "glass-resized"&&previous.Failures.Length==0&&previous.Glass?.FirstPresented==true,"Prior successful Pad glass evidence missing.");
            Need(current.Reservation.OwnerPid==0&&!current.Reservation.Live&&current.ManagedHwnd==null&&!current.FirstPresented,"Pad glass reservation or HWND remains.");
            return failures.ToArray();
        }
        Need(host!=null&&current.Reservation.OwnerPid==(uint)host.Pid&&current.Reservation.Live&&current.Reservation.NativeQuiescent,"Exact live Pad capture reservation missing.");
        Need(current.CaptureClaim&&current.ManagedHwnd!=null&&current.FirstPresented&&current.Generation>0&&!current.Layered&&current.Region&&current.Excluded&&current.Width>0&&current.Height>0,"Current nonlayered Pad glass frame or capture evidence missing.");
        Need(current.WheelPhase==0,"Unexpected Ball wheel marker.");
        if(phase=="glass-resized"){
            Need(previous?.Phase is "glass" or "glass-resized"&&previous.Failures.Length==0,"Prior Pad glass phase missing.");
            Need(host!=null&&previous?.Host!=null&&Same(host,previous.Host),"Pad host changed during resize.");
            if(previous?.Glass is {FirstPresented:true} prior){
                Need(current.ManagedHwnd==prior.ManagedHwnd&&current.Generation==prior.Generation,"Pad resize changed HWND or render session.");
                Need(current.Width!=prior.Width||current.Height!=prior.Height,"Pad dimensions did not change.");
            }else Need(false,"Prior Pad glass frame missing.");
        }
        return failures.ToArray();
    }
    internal static async Task<int> RunAsync(string[] args){
        if(args.Length==2&&args[1]=="--help"){Console.WriteLine("--observe-pad pre <native-pid> | --observe-pad leased <native-pid> <pre.json> | --observe-pad post <native-pid> <leased.json> | --observe-pad glass <native-pid> <pre.json> | --observe-pad glass-resized <native-pid> <glass.json> | --observe-pad glass-post <native-pid> <last-glass.json> | --observe-pad shared <native-pid> <pre.json> | --observe-pad shared-resized <native-pid> <shared.json> | --observe-pad shared-post <native-pid> <last-shared.json>");return 0;}
        if(args.Length is <3 or >4||args[1] is not ("pre" or "leased" or "post" or "glass" or "glass-resized" or "glass-post" or "shared" or "shared-resized" or "shared-post")||!int.TryParse(args[2],out int pid)||pid<=0||(args[1]=="pre"?args.Length!=3:args.Length!=4)){
            Console.Error.WriteLine("Invalid observation arguments; use --observe-pad --help.");return 2;
        }
        try{
            var phase=args[1];var previous=args.Length==4?JsonSerializer.Deserialize<PadEvidence>(File.ReadAllText(args[3]),Json):null;
            var native=ProcessIdentity(pid);
            var local=Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            var originalPath=Path.Combine(local,"TouchAssistant","settings.json");var isolatedPath=Path.Combine(local,"TouchToysNativeDev","ManualTest","settings.json");
            var original=HashFile(originalPath);var isolated=HashFile(isolatedPath);
            var client=new NativeSettingsClient(".ManualNativeTest");
            void Verify(NamedPipeClientStream pipe)=>VerifyPipeOwner(pipe,pid);
            var state=await client.QueryPadPresentationAsync(Verify);
            var windows=Windows(pid,NativeTitle,ManagedClass,Controller);
            var ids=windows.Where(w=>w.Class.StartsWith(ManagedClass,StringComparison.Ordinal)).Select(w=>w.Pid).Distinct().ToArray();
            Identity? host=ids.Length==1?ProcessIdentity(ids[0]):null;
            var guard=GuardExists();var later=await client.QueryPadPresentationAsync(Verify);
            var failures=ValidatePad(phase,native,host,original,isolated,guard,state,windows,previous,previous?.Host!=null&&Exited(previous.Host)).ToList();
            if(later!=state||!Same(native,ProcessIdentity(pid))||GuardExists()!=guard||
                !windows.SequenceEqual(Windows(pid,NativeTitle,ManagedClass,Controller))||
                (host!=null&&!Same(host,ProcessIdentity(host.Pid)))||HashFile(originalPath)!=original||HashFile(isolatedPath)!=isolated)
                failures.Add("State changed during sample; repeat after the component becomes idle.");
            GlassEvidence? glass=null;SharedEvidence? shared=null;
            if(phase is "glass" or "glass-resized" or "glass-post"){
                glass=ReadGlass(await client.ObserveBallGlassAsync(Verify,pad:true),windows,pad:true);
                failures.AddRange(ValidatePadGlass(phase,host,glass,previous));
                var repeatedWindows=Windows(pid,NativeTitle,ManagedClass,Controller);
                var repeated=ReadGlass(await client.ObserveBallGlassAsync(Verify,pad:true),repeatedWindows,pad:true);
                if(repeated!=glass||!windows.SequenceEqual(repeatedWindows)||await client.QueryPadPresentationAsync(Verify)!=state||
                    !Same(native,ProcessIdentity(pid))||(host!=null&&!Same(host,ProcessIdentity(host.Pid)))||GuardExists()!=guard||
                    HashFile(originalPath)!=original||HashFile(isolatedPath)!=isolated)
                    failures.Add("Pad glass state changed during sample.");
            }
            if(phase is "shared" or "shared-resized" or "shared-post"){
                glass=ReadGlass(await client.ObserveBallGlassAsync(Verify,pad:true),windows,pad:true);
                shared=ReadShared(await client.ObserveRoleSharedBackdropAsync(NativeSettingsClient.SharedObservationRole.Pad,Verify,checked((uint)(host?.Pid??previous?.Host?.Pid??0))),glass,"Pad");
                failures.AddRange(ValidateShared(phase,host,glass,shared,Common(previous),"Pad"));
                var repeatedWindows=Windows(pid,NativeTitle,ManagedClass,Controller);
                var repeatedGlass=ReadGlass(await client.ObserveBallGlassAsync(Verify,pad:true),repeatedWindows,pad:true);
                var repeatedShared=ReadShared(await client.ObserveRoleSharedBackdropAsync(NativeSettingsClient.SharedObservationRole.Pad,Verify,checked((uint)(host?.Pid??previous?.Host?.Pid??0))),repeatedGlass,"Pad");
                if(repeatedGlass!=glass||repeatedShared!=shared||!windows.SequenceEqual(repeatedWindows)||
                    await client.QueryPadPresentationAsync(Verify)!=state||!Same(native,ProcessIdentity(pid))||
                    (host!=null&&!Same(host,ProcessIdentity(host.Pid)))||GuardExists()!=guard||HashFile(originalPath)!=original||HashFile(isolatedPath)!=isolated)
                    failures.Add("Pad shared state changed during sample.");
            }
            Console.WriteLine(JsonSerializer.Serialize(new PadEvidence(phase,DateTime.UtcNow,native,host,original,isolated,guard,state,windows,failures.ToArray(),glass,shared),Json));
            return failures.Count==0?0:1;
        }catch(Exception error){Console.Error.WriteLine("Pad observation failed: "+error.Message);return 2;}
    }
    internal static void Test(Action<bool,string> check){
        var n=new Identity(1,1,null,0,0,0,0);var h=new Identity(2,2,null,0,0,0,0);
        var native=new Surface(1,"1","TouchToys.Native.Overlay",NativeTitle,true,-500,100,-140,360);
        var managed=new Surface(2,"2",ManagedClass+"fixture","",true,-500,100,-140,360);
        var controller=new Surface(2,"3","fixture",Controller,true,0,0,100,100);
        var pre=new PadEvidence("pre",DateTime.UtcNow,n,null,"A","B",false,new(new(-500,100,360,260),true,true,false),[native],[]);
        var leased=new PadEvidence("leased",DateTime.UtcNow,n,h,"A","B",true,pre.State with{Visible=false,Leased=true},[native with{Visible=false},managed,controller],[]);
        check(ValidatePad("pre",n,null,"A","B",false,pre.State,pre.Windows,null,false).Length==0,"pad observer pre conditions");
        check(ValidatePad("leased",n,h,"A","B",true,leased.State,leased.Windows,pre,false).Length==0,"pad observer exclusive visibility");
        check(ValidatePad("leased",n,h,"A","B",true,leased.State,[native,managed,controller],pre,false).Length>0,"pad observer rejects dual visibility");
        check(ValidatePad("post",n,null,"A","B",false,pre.State,pre.Windows,leased,true).Length==0,"pad observer confirms prior host exit");
        check(ValidatePad("post",n,null,"A","B",false,pre.State with{Geometry=pre.State.Geometry with{Width=400}},pre.Windows,leased,true).Length>0,"pad observer rejects persistent resize");
        check(ValidatePad("post",n,null,"A","changed",false,pre.State,[native with{Hwnd="4"}],leased,false).Length>=3,"pad observer detects config HWND and exit mismatch");
        check(ValidatePad("leased",n,h,"A","B",true,leased.State with{Leased=false},leased.Windows,pre,false).Length>0,"pad observer rejects absent lease");
        var glass=new GlassEvidence(new(2,true,true),true,"2",true,false,true,true,1,0,360,260);
        var initial=leased with{Phase="glass",Glass=glass};
        var resized=glass with{Width=400,Height=280};
        var changed=managed with{Right=-100,Bottom=380};
        var next=initial with{Phase="glass-resized",Glass=resized,Windows=[native with{Visible=false},changed,controller]};
        check(ValidatePad("glass",n,h,"A","B",true,leased.State,leased.Windows,pre,false).Length==0&&ValidatePadGlass("glass",h,glass,pre).Length==0,"Pad glass first current frame");
        check(ValidatePadGlass("glass",h,glass with{Reservation=new(3,true,true)},pre).Length>0,"Pad glass rejects wrong reservation owner");
        check(ValidatePadGlass("glass",h,glass with{Layered=true},pre).Length>0,"Pad glass rejects layered fallback");
        check(ValidatePadGlass("glass-resized",h,resized with{FirstPresented=false},initial).Length>0,"Pad glass rejects stale or absent resized frame");
        check(ValidatePad("glass-resized",n,h,"A","B",true,leased.State,next.Windows,initial,false).Length==0&&ValidatePadGlass("glass-resized",h,resized,initial).Length==0,"Pad glass resize same host and HWND");
        check(ValidatePadGlass("glass-resized",h,glass,initial).Length>0,"Pad glass rejects unchanged dimensions");
        check(ValidatePadGlass("glass-resized",h,resized with{Generation=2},initial).Length>0,"Pad glass rejects new render generation");
        check(ValidatePadGlass("glass-resized",h,resized with{ManagedHwnd="5"},initial).Length>0,"Pad glass rejects replacement HWND");
        check(ValidatePad("glass-resized",n,h,"A","B",true,leased.State with{Geometry=leased.State.Geometry with{Width=400}},next.Windows,initial,false).Length>0,"Pad glass rejects persisted resize");
        var released=new GlassEvidence(new(0,false,false),true,null,false,false,false,false);
        check(ValidatePad("glass-post",n,null,"A","B",false,pre.State,pre.Windows,next,true).Length==0&&ValidatePadGlass("glass-post",null,released,next).Length==0,"Pad glass post after resize restores original geometry");
        check(ValidatePadGlass("glass-post",null,released with{Reservation=new(2,false,true)},next).Length>0,"Pad glass post rejects outstanding reservation");
        var sharedGlass=glass with{Reservation=new(0,false,false)};
        var shared=new SharedEvidence(new(2,7,true,true,true),1,7);
        var sharedPrior=leased with{Phase="shared",Glass=sharedGlass,Shared=shared};
        check(ValidatePad("shared",n,h,"A","B",true,leased.State,leased.Windows,pre,false).Length==0&&ValidateShared("shared",h,sharedGlass,shared,Common(pre),"Pad").Length==0,"Pad shared exact backend and frame");
        check(ValidateShared("shared",h,glass,shared,Common(pre),"Pad").Length>0,"Pad shared rejects exclusive capture");
        check(ValidateShared("shared",h,sharedGlass,shared with{Presented=6},Common(pre),"Pad").Length>0,"Pad shared rejects stale generation");
        check(ValidateShared("shared",h,sharedGlass with{WheelPhase=1},shared,Common(pre),"Pad").Length>0,"Pad shared rejects Ball wheel marker");
        check(ValidateShared("shared",h,sharedGlass,shared with{Demand=shared.Demand with{OwnerPid=3}},Common(pre),"Pad").Length>0,"Pad shared rejects wrong owner");
        check(ValidateShared("shared",h,sharedGlass,shared with{Prepared=0},Common(pre),"Pad").Length>0,"Pad shared requires prepared marker");
        var sharedResized=sharedGlass with{Width=400,Height=280};
        var sharedNext=sharedPrior with{Phase="shared-resized",Glass=sharedResized,Windows=next.Windows};
        check(ValidatePad("shared-resized",n,h,"A","B",true,leased.State,next.Windows,sharedPrior,false).Length==0&&ValidateShared("shared-resized",h,sharedResized,shared,Common(sharedPrior),"Pad").Length==0,"Pad shared resize same channel and HWND");
        check(ValidateShared("shared-resized",h,sharedGlass,shared,Common(sharedPrior),"Pad").Length>0,"Pad shared rejects unchanged dimensions");
        check(ValidateShared("shared-resized",h,sharedResized,shared with{Demand=shared.Demand with{Generation=8},Presented=8},Common(sharedPrior),"Pad").Length>0,"Pad shared rejects new channel");
        check(ValidateShared("shared-resized",h,sharedResized with{ManagedHwnd="5"},shared,Common(sharedPrior),"Pad").Length>0,"Pad shared rejects replacement HWND");
        check(ValidateShared("shared-resized",h,sharedResized with{Generation=2},shared,Common(sharedPrior),"Pad").Length>0,"Pad shared rejects new composition");
        var noDemand=new SharedEvidence(new(0,0,false,false,false),0,0);
        check(ValidatePad("shared-post",n,null,"A","B",false,pre.State,pre.Windows,sharedNext,true).Length==0&&ValidateShared("shared-post",null,released,noDemand,Common(sharedNext),"Pad").Length==0,"Pad shared post exact exit and restoration");
        check(ValidateShared("shared-post",null,released,shared with{Demand=shared.Demand with{Live=false,LocalCapture=false}},Common(sharedPrior),"Pad").Length>0,"Pad shared post rejects retained demand");
    }
}
