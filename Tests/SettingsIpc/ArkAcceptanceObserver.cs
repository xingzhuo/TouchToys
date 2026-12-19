using System.IO.Pipes;
using System.Text.Json;
using TouchAssistant.Native;
using static BallAcceptanceObserver;

internal static class ArkAcceptanceObserver {
    private const string NativeTitle="TouchToys Native Ark",NativeBubble="TouchToys Native Ark Bubble";
    private const string ManagedClass="TouchToys.Ark.Presentation.",Controller="TouchToys Native TEST - Leased Ark presentation";
    private static readonly JsonSerializerOptions Json=new(){WriteIndented=true};
    internal sealed record ArkEvidence(string Phase,DateTime CapturedUtc,Identity Native,Identity? Host,string OriginalHash,string IsolatedHash,bool Guard,
        NativeSettingsClient.ArkPresentationSnapshot State,Surface[] Windows,string[] Failures,ArkGlassEvidence? Glass=null,ArkSharedEvidence? Shared=null);
    internal sealed record ArkSharedNode(string Hwnd,uint Prepared,uint Presented);
    internal sealed record ArkSharedEvidence(NativeSettingsClient.SharedBackdropObservation Demand,ArkSharedNode[] Nodes);
    internal sealed record ArkNodeEvidence(string Hwnd,string Title,bool Visible,bool Layered,bool Region,bool AffinityKnown,bool Excluded,uint Attached,uint Presented);
    internal sealed record ArkGlassEvidence(NativeSettingsClient.BallGlassObservation Reservation,bool CaptureClaim,ArkNodeEvidence[] Nodes);
    private static ArkGlassEvidence ReadGlass(NativeSettingsClient.BallGlassObservation reservation,Surface[] windows){
        var nodes=windows.Where(w=>w.Class.StartsWith(ManagedClass,StringComparison.Ordinal)).Select(w=>{
            var s=ReadArkSurface(w);
            return new ArkNodeEvidence(w.Hwnd,w.Title,w.Visible,s.Layered,s.Region,s.AffinityKnown,s.Excluded,s.Attached,s.Presented);
        }).ToArray();
        return new(reservation,CaptureClaim(),nodes);
    }
    private static ArkSharedEvidence ReadShared(NativeSettingsClient.SharedBackdropObservation demand,ArkGlassEvidence glass){
        var nodes=glass.Nodes.Select(n=>{
            nint hwnd=unchecked((nint)ulong.Parse(n.Hwnd,System.Globalization.NumberStyles.HexNumber));
            uint Marker(string key){
                ulong value=unchecked((ulong)ReadProperty(hwnd,key));
                if(value>uint.MaxValue)throw new IOException("Invalid Ark shared marker.");
                return (uint)value;
            }
            return new ArkSharedNode(n.Hwnd,Marker("TouchToys.Atrium.Ark.SharedPrepared.v1"),Marker("TouchToys.Atrium.Ark.SharedPresent.v1"));
        }).ToArray();
        return new(demand,nodes);
    }
    private static bool SameShared(ArkSharedEvidence a,ArkSharedEvidence b)=>a.Demand==b.Demand&&a.Nodes.SequenceEqual(b.Nodes);
    internal static string[] ValidateShared(string phase,Identity? host,ArkGlassEvidence? glass,ArkSharedEvidence? shared,ArkEvidence? previous){
        var errors=new List<string>();
        void Need(bool ok,string reason){if(!ok)errors.Add(reason);}
        if(glass==null||shared==null)return ["Ark shared observation unavailable."];
        if(phase=="shared-post"){
            Need(shared.Demand==new NativeSettingsClient.SharedBackdropObservation(0,0,false,false,false)&&shared.Nodes.Length==0,"Ark shared demand or markers remain.");
            Need(glass.Reservation.OwnerPid==0&&!glass.Reservation.Live&&glass.Nodes.Length==0,"Ark old nodes or exclusive reservation remain.");
            Need(previous?.Phase is "shared" or "shared-expanded" or "shared-collapsed"&&previous.Failures.Length==0&&previous.Shared is {Demand.Live:true,Demand.Published:true},"Prior successful Ark shared evidence missing.");
            return errors.ToArray();
        }
        var demand=shared.Demand;
        Need(host!=null&&demand.OwnerPid==(uint)host.Pid&&demand.Generation>0&&demand.Live&&demand.Published&&demand.LocalCapture,"Exact native Ark capture publication missing.");
        Need(glass.Reservation.OwnerPid==0&&!glass.Reservation.Live&&!glass.Reservation.NativeQuiescent&&glass.CaptureClaim,"Ark shared mode has exclusive consumer capture or inactive native capture.");
        var nodes=glass.Nodes;
        Need(nodes.Length>0&&nodes.Select(n=>n.Hwnd).Distinct().Count()==nodes.Length&&nodes.Select(n=>n.Title).Distinct().Count()==nodes.Length&&nodes.Select(n=>n.Hwnd).SequenceEqual(shared.Nodes.Select(n=>n.Hwnd)),"Ark shared node inventory mismatch.");
        Need(nodes.All(n=>!n.Layered&&n.Region&&n.AffinityKnown&&n.Excluded),"All Ark shared nodes must remain prepared and excluded.");
        Need(shared.Nodes.All(n=>n.Prepared==1),"Ark prepared marker missing.");
        var visible=nodes.Where(n=>n.Visible).ToArray();
        Need(visible.Count(n=>n.Title=="TouchToys Native TEST - Ark main")==1&&visible.All(n=>n.Attached>0&&n.Attached==n.Presented)&&visible.Select(n=>n.Attached).Distinct().Count()==1,"Visible Ark nodes lack current common composition.");
        Need(nodes.Where(n=>!n.Visible).All(n=>n.Attached==0&&n.Presented==0),"Hidden Ark node retains an attachment or frame.");
        for(int i=0;i<Math.Min(nodes.Length,shared.Nodes.Length);i++)
            Need(shared.Nodes[i].Presented==(nodes[i].Visible?demand.Generation:0),"Ark node shared frame is stale or hidden.");
        if(phase is "shared-expanded" or "shared-collapsed"){
            bool opening=phase=="shared-expanded";
            Need(previous!=null&&previous.Failures.Length==0&&(opening?previous.Phase is "shared" or "shared-collapsed":previous.Phase=="shared-expanded"),"Prior Ark shared phase missing.");
            Need(host!=null&&previous?.Host!=null&&Same(host,previous.Host)&&previous.Shared?.Demand.Generation==demand.Generation,"Ark shared host or channel changed.");
            if(previous?.Glass is { } prior){
                Need(nodes.Select(n=>(n.Hwnd,n.Title)).SequenceEqual(prior.Nodes.Select(n=>(n.Hwnd,n.Title))),"Ark shared inventory changed.");
                var oldVisible=prior.Nodes.Where(n=>n.Visible).ToArray();
                Need(visible.Length>0&&oldVisible.Length>0&&visible[0].Attached==oldVisible[0].Attached,"Ark shared composition changed.");
                var before=oldVisible.Select(n=>n.Hwnd).ToHashSet();var after=visible.Select(n=>n.Hwnd).ToHashSet();
                Need(opening?after.IsProperSupersetOf(before):after.IsProperSubsetOf(before),"Expected a bubble attachment or release; pinned bubbles may remain.");
            }else Need(false,"Prior Ark shared node evidence missing.");
        }
        return errors.ToArray();
    }
    private static bool SameGlass(ArkGlassEvidence a,ArkGlassEvidence b)=>a.Reservation==b.Reservation&&a.CaptureClaim==b.CaptureClaim&&a.Nodes.SequenceEqual(b.Nodes);
    internal static string[] ValidateGlass(string phase,Identity? host,ArkGlassEvidence? current,ArkEvidence? previous){
        var errors=new List<string>();
        void Need(bool ok,string reason){if(!ok)errors.Add(reason);}
        if(current==null)return ["Ark glass observation unavailable."];
        if(phase=="glass-post"){
            Need(current.Reservation.OwnerPid==0&&!current.Reservation.Live&&current.Nodes.Length==0,"Ark reservation or old nodes remain.");
            Need(previous?.Phase is "glass" or "glass-expanded" or "glass-collapsed"&&previous.Glass!=null&&previous.Failures.Length==0,"Prior successful Ark glass evidence missing.");
            return errors.ToArray();
        }
        Need(host!=null&&current.Reservation.OwnerPid==(uint)host.Pid&&current.Reservation.Live&&current.Reservation.NativeQuiescent,"Exact live Ark capture reservation missing.");
        Need(current.CaptureClaim,"Shared capture claim missing.");
        var visible=current.Nodes.Where(n=>n.Visible).ToArray();
        var hidden=current.Nodes.Where(n=>!n.Visible).ToArray();
        Need(current.Nodes.Select(n=>n.Hwnd).Distinct().Count()==current.Nodes.Length&&current.Nodes.Select(n=>n.Title).Distinct().Count()==current.Nodes.Length,"Duplicate Ark node evidence.");
        Need(visible.Count(n=>n.Title=="TouchToys Native TEST - Ark main")==1,"Main glass node is not visible.");
        Need(visible.Length>0&&visible.All(n=>!n.Layered&&n.Region&&n.AffinityKnown&&n.Excluded&&n.Attached>0&&n.Attached==n.Presented)&&visible.Select(n=>n.Attached).Distinct().Count()==1,"Visible nodes lack a common current glass generation.");
        Need(hidden.All(n=>n.Attached==0&&n.Presented==0&&!n.Excluded&&(n.Layered||n.AffinityKnown)),"Hidden nodes still attached, presented or capture-excluded.");
        if(phase is "glass-expanded" or "glass-collapsed"){
            bool opening=phase=="glass-expanded";
            Need(previous!=null&&previous.Failures.Length==0&&(opening?previous.Phase is "glass" or "glass-collapsed":previous.Phase=="glass-expanded"),"Prior Ark phase missing.");
            Need(host!=null&&previous?.Host!=null&&Same(host,previous.Host),"Ark host identity changed.");
            if(previous?.Glass is { } prior){
                Need(current.Nodes.Select(n=>(n.Hwnd,n.Title)).SequenceEqual(prior.Nodes.Select(n=>(n.Hwnd,n.Title))),"Ark window inventory changed.");
                var oldVisible=prior.Nodes.Where(n=>n.Visible).ToArray();
                Need(visible.Length>0&&oldVisible.Length>0&&visible[0].Attached==oldVisible[0].Attached,"Ark render session generation changed.");
                var oldSet=oldVisible.Select(n=>n.Hwnd).ToHashSet();var newSet=visible.Select(n=>n.Hwnd).ToHashSet();
                Need(opening?newSet.IsProperSupersetOf(oldSet):newSet.IsProperSubsetOf(oldSet),"Expected at least one bubble to attach or detach; pinned bubbles may remain.");
            }else Need(false,"Prior Ark glass node evidence missing.");
        }
        return errors.ToArray();
    }
    private static Surface[] Capture(int pid)=>Windows(pid,NativeTitle,ManagedClass,Controller).Concat(Windows(pid,NativeBubble,ManagedClass,Controller))
        .Distinct().OrderBy(w=>w.Pid).ThenBy(w=>w.Hwnd,StringComparer.Ordinal).ToArray();
    internal static string[] ValidateArk(string phase,Identity native,Identity? host,string original,string isolated,bool guard,
        NativeSettingsClient.ArkPresentationSnapshot state,Surface[] windows,ArkEvidence? previous,bool exited){
        var failures=new List<string>();
        void Require(bool ok,string reason){if(!ok)failures.Add(reason);}
        var main=windows.Where(w=>w.Pid==native.Pid&&w.Title==NativeTitle&&w.Class=="TouchToys.Native.Overlay").ToArray();
        var bubbles=windows.Where(w=>w.Pid==native.Pid&&w.Title==NativeBubble&&w.Class=="TouchToys.Native.Overlay").ToArray();
        var managed=windows.Where(w=>w.Class.StartsWith(ManagedClass,StringComparison.Ordinal)).ToArray();
        var controllers=windows.Where(w=>w.Title==Controller).ToArray();
        Require(main.Length==1&&bubbles.Length==state.Header.Count,"Native Ark node count mismatch.");
        Require(state.Enabled&&original!="MISSING"&&isolated!="MISSING","Missing enabled state or settings evidence.");
        Require(windows.Select(w=>w.Hwnd).Distinct().Count()==windows.Length,"Duplicate HWND evidence.");
        if(phase is "leased" or "glass" or "glass-expanded" or "glass-collapsed"){
            var titles=new HashSet<string>(managed.Select(w=>w.Title),StringComparer.Ordinal);
            Require(titles.Count==state.Header.Count+1&&titles.Contains("TouchToys Native TEST - Ark main")&&
                Enumerable.Range(0,state.Header.Count).All(i=>titles.Contains("TouchToys Native TEST - Ark bubble "+i.ToString(System.Globalization.CultureInfo.InvariantCulture))),"Managed Ark slot title inventory mismatch.");
        }
        if(phase is "leased" or "glass" or "glass-expanded" or "glass-collapsed"){
            Require(state.Leased&&!state.Visible&&main.Concat(bubbles).All(w=>!w.Visible)&&guard,"Native Ark still visible or lease missing.");
            Require(host!=null&&managed.Length==state.Header.Count+1&&managed.All(w=>w.Pid==host.Pid)&&managed.Any(w=>w.Visible),"Managed Ark nodes missing, duplicate owner or all hidden.");
            Require(host!=null&&controllers.Length==1&&controllers[0].Pid==host.Pid&&controllers[0].Visible,"Matching controller missing.");
        }else{
            Require(!state.Leased&&state.Visible&&main.Length==1&&main[0].Visible,"Native Ark main is not restored.");
            Require(!guard&&host==null&&managed.Length==0&&controllers.Length==0,"Prior host/guard remains.");
        }
        if(phase!="pre"){
            Require(previous!=null&&(phase is "leased" or "glass"?previous.Phase=="pre":phase=="glass-expanded"?previous.Phase is "glass" or "glass-collapsed":phase=="glass-collapsed"?previous.Phase=="glass-expanded":previous.Phase is "leased" or "glass" or "glass-expanded" or "glass-collapsed")&&previous.Failures.Length==0,"Prior phase missing or failed.");
            if(previous!=null){
                Require(Same(native,previous.Native)&&state.Header==previous.State.Header,"Native owner or original layout geometry changed.");
                Require(original==previous.OriginalHash&&isolated==previous.IsolatedHash,"Configuration changed.");
                Require(main.Concat(bubbles).Select(w=>w.Hwnd).OrderBy(x=>x).SequenceEqual(previous.Windows.Where(w=>w.Pid==native.Pid&&(w.Title==NativeTitle||w.Title==NativeBubble)).Select(w=>w.Hwnd).OrderBy(x=>x)),"Native node HWND set changed.");
            }
            if(phase is "post" or "glass-post")Require(previous?.Host!=null&&exited,"Prior managed process exit not proven.");
        }
        return failures.ToArray();
    }
    internal static async Task<int> RunAsync(string[] args){
        if(args.Length==2&&args[1]=="--help"){Console.WriteLine("--observe-ark pre <native-pid> | --observe-ark leased <native-pid> <pre.json> | --observe-ark post <native-pid> <leased.json> | --observe-ark glass <native-pid> <pre.json> | --observe-ark glass-expanded <native-pid> <glass.json> | --observe-ark glass-collapsed <native-pid> <expanded.json> | --observe-ark glass-post <native-pid> <last-glass.json> | --observe-ark shared <native-pid> <pre.json> | --observe-ark shared-expanded <native-pid> <shared.json> | --observe-ark shared-collapsed <native-pid> <expanded.json> | --observe-ark shared-post <native-pid> <last-shared.json>");return 0;}
        if(args.Length is <3 or >4||args[1] is not ("pre" or "leased" or "post" or "glass" or "glass-expanded" or "glass-collapsed" or "glass-post" or "shared" or "shared-expanded" or "shared-collapsed" or "shared-post")||!int.TryParse(args[2],out int pid)||pid<=0||(args[1]=="pre"?args.Length!=3:args.Length!=4)){Console.Error.WriteLine("Invalid Ark observation arguments.");return 2;}
        try{
            var phase=args[1];var previous=args.Length==4?JsonSerializer.Deserialize<ArkEvidence>(File.ReadAllText(args[3]),Json):null;
            var native=ProcessIdentity(pid);var local=Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            var op=Path.Combine(local,"TouchAssistant","settings.json");var ip=Path.Combine(local,"TouchToysNativeDev","ManualTest","settings.json");
            var original=HashFile(op);var isolated=HashFile(ip);var client=new NativeSettingsClient(".ManualNativeTest");
            void Verify(NamedPipeClientStream p)=>VerifyPipeOwner(p,pid);
            var state=await client.QueryArkPresentationAsync(Verify);var windows=Capture(pid);var ids=windows.Where(w=>w.Class.StartsWith(ManagedClass,StringComparison.Ordinal)).Select(w=>w.Pid).Distinct().ToArray();
            Identity? host=ids.Length==1?ProcessIdentity(ids[0]):null;var guard=GuardExists();
            string basePhase=phase.StartsWith("shared",StringComparison.Ordinal)?"glass"+phase.Substring(6):phase;
            var basePrevious=previous?.Phase.StartsWith("shared",StringComparison.Ordinal)==true?previous with{Phase="glass"+previous.Phase.Substring(6)}:previous;
            var failures=ValidateArk(basePhase,native,host,original,isolated,guard,state,windows,basePrevious,previous?.Host!=null&&Exited(previous.Host)).ToList();
            if(await client.QueryArkPresentationAsync(Verify)!=state||!Same(native,ProcessIdentity(pid))||guard!=GuardExists()||!windows.SequenceEqual(Capture(pid))||
                (host!=null&&!Same(host,ProcessIdentity(host.Pid)))||original!=HashFile(op)||isolated!=HashFile(ip))failures.Add("Observation changed; repeat while idle.");
            ArkGlassEvidence? glass=null;ArkSharedEvidence? shared=null;
            if(phase is "glass" or "glass-expanded" or "glass-collapsed" or "glass-post"){
                glass=ReadGlass(await client.ObserveBallGlassAsync(Verify,ark:true),windows);
                failures.AddRange(ValidateGlass(phase,host,glass,previous));
                var later=Capture(pid);
                var repeated=ReadGlass(await client.ObserveBallGlassAsync(Verify,ark:true),later);
                if(!windows.SequenceEqual(later)||!SameGlass(glass,repeated)||!Same(native,ProcessIdentity(pid))||
                    (host!=null&&!Same(host,ProcessIdentity(host.Pid)))||original!=HashFile(op)||isolated!=HashFile(ip)||guard!=GuardExists())
                    failures.Add("Ark glass observation changed; repeat while idle.");
            }
            if(phase is "shared" or "shared-expanded" or "shared-collapsed" or "shared-post"){
                glass=ReadGlass(await client.ObserveBallGlassAsync(Verify,ark:true),windows);
                shared=ReadShared(await client.ObserveRoleSharedBackdropAsync(NativeSettingsClient.SharedObservationRole.Ark,Verify,checked((uint)(host?.Pid??previous?.Host?.Pid??0))),glass);
                failures.AddRange(ValidateShared(phase,host,glass,shared,previous));
                var later=Capture(pid);
                var repeated=ReadGlass(await client.ObserveBallGlassAsync(Verify,ark:true),later);
                var repeatedShared=ReadShared(await client.ObserveRoleSharedBackdropAsync(NativeSettingsClient.SharedObservationRole.Ark,Verify,checked((uint)(host?.Pid??previous?.Host?.Pid??0))),repeated);
                if(!windows.SequenceEqual(later)||!SameGlass(glass,repeated)||!SameShared(shared,repeatedShared)||
                    await client.QueryArkPresentationAsync(Verify)!=state||!Same(native,ProcessIdentity(pid))||
                    (host!=null&&!Same(host,ProcessIdentity(host.Pid)))||original!=HashFile(op)||isolated!=HashFile(ip)||guard!=GuardExists())
                    failures.Add("Ark shared observation changed; repeat while idle.");
            }
            Console.WriteLine(JsonSerializer.Serialize(new ArkEvidence(phase,DateTime.UtcNow,native,host,original,isolated,guard,state,windows,failures.ToArray(),glass,shared),Json));
            return failures.Count==0?0:1;
        }catch(Exception error){Console.Error.WriteLine("Ark observation failed: "+error.Message);return 2;}
    }
    internal static void Test(Action<bool,string> check){
        var n=new Identity(1,1,null,0,0,0,0);var h=new Identity(2,2,null,0,0,0,0);
        var main=new Surface(1,"1","TouchToys.Native.Overlay",NativeTitle,true,0,0,50,50);
        var bubble=new Surface(1,"2","TouchToys.Native.Overlay",NativeBubble,false,100,0,150,50);
        var managed=new Surface(2,"3",ManagedClass+"fixture","TouchToys Native TEST - Ark main",true,0,0,50,50);
        var child=managed with{Hwnd="4",Visible=false,Title="TouchToys Native TEST - Ark bubble 0"};var controller=new Surface(2,"5","fixture",Controller,true,0,0,100,100);
        var pre=new ArkEvidence("pre",DateTime.UtcNow,n,null,"A","B",false,new(new(0,0,1),true,true,false),[main,bubble],[]);
        var leased=new ArkEvidence("leased",DateTime.UtcNow,n,h,"A","B",true,pre.State with{Visible=false,Leased=true},[main with{Visible=false},bubble,managed,child,controller],[]);
        check(ValidateArk("pre",n,null,"A","B",false,pre.State,pre.Windows,null,false).Length==0,"ark observer pre node count");
        check(ValidateArk("leased",n,h,"A","B",true,leased.State,leased.Windows,pre,false).Length==0,"ark observer multi-window exclusivity");
        check(ValidateArk("leased",n,h,"A","B",true,leased.State,[main with{Visible=false},bubble with{Visible=true},managed,child,controller],pre,false).Length>0,"ark observer rejects visible native bubble");
        check(ValidateArk("leased",n,h,"A","B",true,leased.State,[main with{Visible=false},bubble,managed,controller],pre,false).Length>0,"ark observer rejects missing managed node");
        check(ValidateArk("leased",n,h,"A","B",true,leased.State,[main with{Visible=false},bubble,managed,child with{Title=managed.Title},controller],pre,false).Length>0,"ark observer rejects duplicate role titles");
        check(ValidateArk("post",n,null,"A","B",false,pre.State,pre.Windows,leased,true).Length==0,"ark observer restored node set and process exit");
        check(ValidateArk("post",n,null,"A","changed",false,pre.State,[main,bubble with{Hwnd="6"}],leased,false).Length>=3,"ark observer rejects changed node/hash/exit");
        var root=new ArkNodeEvidence("3",managed.Title,true,false,true,true,true,1,1);
        var folded=new ArkNodeEvidence("4",child.Title,false,true,false,false,false,0,0);
        var glass=new ArkGlassEvidence(new(2,true,true),true,[root,folded]);
        var initial=leased with{Phase="glass",Glass=glass};
        var expanded=glass with{Nodes=[root,folded with{Visible=true,Layered=false,Region=true,AffinityKnown=true,Excluded=true,Attached=1,Presented=1}]};
        var opened=initial with{Phase="glass-expanded",Glass=expanded,Windows=[main with{Visible=false},bubble,managed,child with{Visible=true},controller]};
        var detached=glass with{Nodes=[root,folded with{Layered=false,AffinityKnown=true}]};
        check(ValidateArk("glass",n,h,"A","B",true,leased.State,leased.Windows,pre,false).Length==0&&ValidateGlass("glass",h,glass,pre).Length==0,"Ark glass initial current frame");
        check(ValidateGlass("glass",h,glass with{Reservation=new(3,true,true)},pre).Length>0,"Ark glass rejects wrong owner");
        check(ValidateGlass("glass",h,glass with{Nodes=[root,folded with{Attached=1}]},pre).Length>0,"Ark glass rejects attached hidden bubble");
        check(ValidateGlass("glass",h,glass with{Nodes=[root,folded with{AffinityKnown=true,Excluded=true}]},pre).Length>0,"Ark glass rejects capture exclusion even on hidden layered bubble");
        check(ValidateGlass("glass-expanded",h,expanded,initial).Length==0&&ValidateArk("glass-expanded",n,h,"A","B",true,leased.State,opened.Windows,initial,false).Length==0,"Ark glass expands in same session");
        check(ValidateGlass("glass-expanded",h,expanded with{Nodes=[root,expanded.Nodes[1] with{Attached=2,Presented=2}]},initial).Length>0,"Ark glass rejects divergent node generation");
        check(ValidateGlass("glass-collapsed",h,detached,opened).Length==0,"Ark glass collapse proves detached bubble");
        check(ValidateGlass("glass-collapsed",h,detached with{Nodes=[root,detached.Nodes[1] with{Excluded=true}]},opened).Length>0,"Ark glass rejects hidden excluded surface");
        check(ValidateGlass("glass-collapsed",h,expanded,opened).Length>0,"Ark glass rejects no bubble release");
        var released=new ArkGlassEvidence(new(0,false,false),true,[]);
        check(ValidateGlass("glass-post",null,released,opened).Length==0&&ValidateArk("glass-post",n,null,"A","B",false,pre.State,pre.Windows,opened,true).Length==0,"Ark glass post verifies process exit and original inventory");
        check(ValidateGlass("glass-post",null,released with{Reservation=new(2,false,true)},opened).Length>0,"Ark glass post rejects surviving reservation");
        var sharedGlass=glass with{Reservation=new(0,false,false),Nodes=[root,folded with{Layered=false,Region=true,AffinityKnown=true,Excluded=true}]};
        var shared=new ArkSharedEvidence(new(2,7,true,true,true),[new("3",1,7),new("4",1,0)]);
        var sharedPrior=initial with{Phase="shared",Glass=sharedGlass,Shared=shared};
        var sharedOpen=sharedGlass with{Nodes=expanded.Nodes};
        var sharedOpenMarkers=shared with{Nodes=[new("3",1,7),new("4",1,7)]};
        var sharedOpened=opened with{Phase="shared-expanded",Glass=sharedOpen,Shared=sharedOpenMarkers};
        check(ValidateShared("shared",h,sharedGlass,shared,pre).Length==0,"Ark shared initial complete prepared inventory");
        check(ValidateShared("shared",h,glass,shared,pre).Length>0,"Ark shared rejects exclusive and layered path");
        check(ValidateShared("shared",h,sharedGlass,shared with{Demand=shared.Demand with{Published=false}},pre).Length>0,"Ark shared rejects no published frame");
        check(ValidateShared("shared",h,sharedGlass,shared with{Nodes=[new("3",1,6),new("4",1,0)]},pre).Length>0,"Ark shared rejects stale generation");
        check(ValidateShared("shared",h,sharedGlass,shared with{Nodes=[new("3",1,7),new("4",1,7)]},pre).Length>0,"Ark shared rejects hidden current frame");
        check(ValidateShared("shared",h,sharedGlass with{Nodes=[root,sharedGlass.Nodes[1] with{Attached=1}]},shared,pre).Length>0,"Ark shared rejects hidden renderer");
        check(ValidateShared("shared",h,sharedGlass with{Nodes=[root,sharedGlass.Nodes[1] with{Excluded=false}]},shared,pre).Length>0,"Ark shared requires hidden exclusion");
        check(ValidateShared("shared",h,sharedGlass,shared with{Nodes=[new("3",1,7),new("4",0,0)]},pre).Length>0,"Ark shared requires hidden preparation");
        check(ValidateShared("shared-expanded",h,sharedOpen,sharedOpenMarkers,sharedPrior).Length==0,"Ark shared expand same channel");
        check(ValidateShared("shared-collapsed",h,sharedGlass,shared,sharedOpened).Length==0,"Ark shared collapse releases renderer");
        check(ValidateShared("shared-expanded",h,sharedOpen,sharedOpenMarkers with{Demand=shared.Demand with{Generation=8},Nodes=[new("3",1,8),new("4",1,8)]},sharedPrior).Length>0,"Ark shared rejects replaced channel");
        check(ValidateShared("shared-collapsed",h,sharedOpen,sharedOpenMarkers,sharedOpened).Length>0,"Ark shared requires proper subset");
        var noDemand=new ArkSharedEvidence(new(0,0,false,false,false),[]);
        check(ValidateShared("shared-post",null,released,noDemand,sharedOpened).Length==0,"Ark shared post fully released");
        check(ValidateShared("shared-post",null,released,shared with{Demand=shared.Demand with{Live=false,LocalCapture=false},Nodes=[]},sharedOpened).Length>0,"Ark shared rejects quarantined demand");
    }
}
