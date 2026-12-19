using System.IO.Pipes;
using System.Text.Json;
using TouchAssistant.Native;
using static BallAcceptanceObserver;
internal static class GamepadAcceptanceObserver {
    private const string NativeTitle="TouchToys Native Gamepad Control",Selector="TouchToys Native Gamepad Selector",Shield="TouchToys Native Gamepad Shield";
    private const string ManagedSelectorTitle="TouchToys Native TEST - Gamepad selector";
    private const string ManagedClass="TouchToys.Gamepad.",ManagedShield="TouchToys.GamepadShield.Presentation.",Controller="TouchToys Native TEST - Leased Gamepad presentation";
    private static readonly JsonSerializerOptions Json=new(){WriteIndented=true};
    internal sealed record GamepadEvidence(string Phase,DateTime CapturedUtc,Identity Native,Identity? Host,string OriginalHash,string IsolatedHash,bool Guard,
        NativeSettingsClient.GamepadPresentationSnapshot State,Surface[] Windows,string[] Failures,NativeSettingsClient.GamepadNodeInventory? Inventory=null,NativeSettingsClient.GamepadObservation? Observation=null,GamepadGlassEvidence? Glass=null,GamepadSharedEvidence? Shared=null);
    internal sealed record SharedNode(string Hwnd,uint Prepared,uint Bound,uint Presented,uint InputReady);
    internal sealed record GamepadSharedEvidence(NativeSettingsClient.SharedBackdropObservation Demand,SharedNode[] Nodes);
    internal sealed record GlassNode(string Hwnd,GamepadPresentationNodeRole Role,bool Visible,bool Layered,bool Region,bool AffinityKnown,bool Excluded,uint Attached,uint Presented,bool AlphaOne);
    internal sealed record GamepadGlassEvidence(NativeSettingsClient.BallGlassObservation Reservation,bool CaptureClaim,GlassNode[] Nodes);
    [System.Runtime.InteropServices.DllImport("user32.dll")]private static extern bool GetLayeredWindowAttributes(nint hwnd,out uint key,out byte alpha,out uint flags);
    private static GamepadGlassEvidence ReadGlass(NativeSettingsClient.BallGlassObservation reservation,Surface[] windows){
        var nodes=windows.Where(Managed).Select(w=>{
            var role=Role(w);var s=ReadArkSurface(w,gamepad:true);
            nint hwnd=unchecked((nint)ulong.Parse(w.Hwnd,System.Globalization.NumberStyles.HexNumber));
            bool alphaOne=role==GamepadPresentationNodeRole.Shield&&GetLayeredWindowAttributes(hwnd,out _,out byte alpha,out uint flags)&&alpha==1&&flags==2;
            return new GlassNode(w.Hwnd,role,w.Visible,s.Layered,s.Region,s.AffinityKnown,s.Excluded,s.Attached,s.Presented,alphaOne);
        }).ToArray();
        return new(reservation,CaptureClaim(),nodes);
    }
    private static GamepadSharedEvidence ReadShared(NativeSettingsClient.SharedBackdropObservation demand,GamepadGlassEvidence glass){
        return new(demand,glass.Nodes.Select(n=>{
            nint hwnd=unchecked((nint)ulong.Parse(n.Hwnd,System.Globalization.NumberStyles.HexNumber));
            uint Marker(string suffix){
                ulong value=unchecked((ulong)ReadProperty(hwnd,"TouchToys.Atrium.Gamepad."+suffix+".v1"));
                if(value>uint.MaxValue)throw new IOException("Invalid Gamepad shared marker.");
                return (uint)value;
            }
            return new SharedNode(n.Hwnd,Marker("SharedPrepared"),Marker("SharedBound"),Marker("SharedPresent"),Marker("SharedInputReady"));
        }).ToArray());
    }
    private static bool SameShared(GamepadSharedEvidence a,GamepadSharedEvidence b)=>a.Demand==b.Demand&&a.Nodes.SequenceEqual(b.Nodes);
    private static bool SameGlass(GamepadGlassEvidence a,GamepadGlassEvidence b)=>a.Reservation==b.Reservation&&a.CaptureClaim==b.CaptureClaim&&a.Nodes.SequenceEqual(b.Nodes);
    internal static string[] ValidateShared(string phase,Identity? host,GamepadGlassEvidence? glass,GamepadSharedEvidence? shared,GamepadEvidence? previous,NativeSettingsClient.GamepadObservation? observation){
        var errors=new List<string>();
        void Need(bool ok,string message){if(!ok)errors.Add(message);}
        if(glass==null||shared==null)return ["Gamepad shared evidence unavailable."];
        if(phase=="shared-post"){
            Need(previous?.Phase is "shared" or "shared-switched"&&previous.Failures.Length==0&&previous.Shared is {Demand.Live:true,Demand.Published:true},"Prior successful shared Gamepad evidence missing.");
            Need(shared.Demand==new NativeSettingsClient.SharedBackdropObservation(0,0,false,false,false)&&shared.Nodes.Length==0,"Gamepad shared demand or markers remain.");
            Need(glass.Nodes.Length==0&&glass.Reservation.OwnerPid==0&&!glass.Reservation.Live,"Gamepad renderer nodes or exclusive reservation remain.");
            return errors.ToArray();
        }
        var demand=shared.Demand;
        Need(host!=null&&demand.OwnerPid==(uint)host.Pid&&demand.Generation>0&&demand.Live&&demand.Published&&demand.LocalCapture,"Exact native Gamepad shared capture publication missing.");
        Need(glass.Reservation.OwnerPid==0&&!glass.Reservation.Live&&!glass.Reservation.NativeQuiescent&&glass.CaptureClaim,"Gamepad shared mode has exclusive capture or inactive native capture.");
        var nodes=glass.Nodes;
        var visuals=nodes.Where(n=>n.Role!=GamepadPresentationNodeRole.Shield).ToArray();
        var shields=nodes.Where(n=>n.Role==GamepadPresentationNodeRole.Shield).ToArray();
        Need(observation!=null&&host!=null&&observation.HostPid==(uint)host.Pid&&observation.Generation>0&&
            observation.Windows.Length==nodes.Length&&nodes.Select(n=>n.Hwnd).Distinct().Count()==nodes.Length&&
            nodes.All(n=>ulong.TryParse(n.Hwnd,System.Globalization.NumberStyles.HexNumber,null,out ulong hwnd)&&observation.Windows.Count(w=>w.Hwnd==hwnd&&w.Role==n.Role)==1),
            "Shared nodes differ from exact registered layout.");
        Need(nodes.Select(n=>n.Hwnd).SequenceEqual(shared.Nodes.Select(n=>n.Hwnd)),"Shared marker inventory differs from observed windows.");
        Need(visuals.Length is >=1 and <=8&&visuals.Any(n=>n.Role==GamepadPresentationNodeRole.Control)&&visuals.Count(n=>n.Role==GamepadPresentationNodeRole.Selector)<=1&&
            visuals.All(n=>n.Visible&&!n.Layered&&n.Region&&n.AffinityKnown&&n.Excluded&&n.Attached>0&&n.Presented==n.Attached)&&visuals.Select(n=>n.Attached).Distinct().Count()==1,"Visible visuals lack common current nonlayered composition.");
        Need(shields.All(n=>n.Visible&&n.Layered&&n.AlphaOne&&!n.Excluded&&n.Attached==0&&n.Presented==0),"Shield not alpha-one input-only or has renderer.");
        for(int i=0;i<Math.Min(nodes.Length,shared.Nodes.Length);i++){
            var marker=shared.Nodes[i];
            if(nodes[i].Role==GamepadPresentationNodeRole.Shield)
                Need(marker.Prepared==0&&marker.Bound==0&&marker.Presented==0&&marker.InputReady==0,"Shield has shared renderer markers.");
            else Need(marker.Prepared==1&&marker.Bound==observation?.Generation&&marker.Presented==demand.Generation&&marker.InputReady==demand.Generation,"Visual shared preparation, layout binding, current frame or input-ready marker missing/stale.");
        }
        if(phase=="shared-switched"){
            Need(previous?.Phase is "shared" or "shared-switched"&&previous.Failures.Length==0&&previous.Shared is {Demand.Live:true,Demand.Published:true},"Prior shared layout evidence missing.");
            Need(host!=null&&previous?.Host!=null&&Same(host,previous.Host)&&previous.Shared?.Demand.Generation==demand.Generation,"Shared Gamepad host or channel changed.");
            var old=previous?.Glass?.Nodes.FirstOrDefault(n=>n.Role!=GamepadPresentationNodeRole.Shield);
            Need(old!=null&&visuals.Length>0&&old.Attached>0&&old.Attached!=uint.MaxValue&&visuals[0].Attached==old.Attached+1,"Expected one new composition generation on same channel.");
            Need(previous?.Observation is { } before&&observation!=null&&before.Generation!=uint.MaxValue&&observation.Generation==before.Generation+1&&observation.Layout!=before.Layout,"Expected sequential distinct layout.");
        }
        return errors.ToArray();
    }
    internal static string[] ValidateGlass(string phase,Identity? host,GamepadGlassEvidence? current,GamepadEvidence? previous,NativeSettingsClient.GamepadObservation? observation){
        var errors=new List<string>();
        void Need(bool value,string message){if(!value)errors.Add(message);}
        if(current==null)return ["Gamepad glass evidence unavailable."];
        if(phase=="glass-post"){
            Need(previous?.Phase is "glass" or "glass-switched"&&previous.Glass!=null&&previous.Failures.Length==0,"Prior successful glass evidence missing.");
            Need(current.Nodes.Length==0&&current.Reservation.OwnerPid==0&&!current.Reservation.Live,"Gamepad glass nodes or reservation remain.");
            return errors.ToArray();
        }
        Need(host!=null&&current.Reservation.OwnerPid==(uint)host.Pid&&current.Reservation.Live&&current.Reservation.NativeQuiescent&&current.CaptureClaim,"Exact live gamepad capture reservation missing.");
        var visuals=current.Nodes.Where(n=>n.Role!=GamepadPresentationNodeRole.Shield).ToArray();
        var shields=current.Nodes.Where(n=>n.Role==GamepadPresentationNodeRole.Shield).ToArray();
        Need(observation!=null&&observation.Windows.Length==current.Nodes.Length&&current.Nodes.Select(n=>n.Hwnd).Distinct().Count()==current.Nodes.Length&&
            current.Nodes.All(n=>ulong.TryParse(n.Hwnd,System.Globalization.NumberStyles.HexNumber,null,out ulong hwnd)&&observation.Windows.Count(w=>w.Hwnd==hwnd&&w.Role==n.Role)==1),"Glass nodes differ from registered window inventory.");
        Need(visuals.Length is >=1 and <=8&&visuals.Any(n=>n.Role==GamepadPresentationNodeRole.Control)&&visuals.Count(n=>n.Role==GamepadPresentationNodeRole.Selector)<=1&&
            visuals.All(n=>n.Visible&&!n.Layered&&n.Region&&n.AffinityKnown&&n.Excluded&&n.Attached>0&&n.Presented==n.Attached)&&visuals.Select(n=>n.Attached).Distinct().Count()==1,"Visible controls lack common current nonlayered glass generation.");
        Need(shields.All(n=>n.Visible&&n.Layered&&n.AlphaOne&&!n.Excluded&&n.Attached==0&&n.Presented==0),"Shield no longer alpha-one input-only or has glass attachment.");
        if(phase=="glass-switched"){
            Need(previous?.Phase is "glass" or "glass-switched"&&previous.Failures.Length==0&&previous.Glass!=null,"Prior glass layout evidence missing.");
            var old=previous?.Glass?.Nodes.FirstOrDefault(n=>n.Role!=GamepadPresentationNodeRole.Shield);
            Need(old!=null&&visuals.Length>0&&old.Attached>0&&old.Attached!=uint.MaxValue&&visuals[0].Attached==old.Attached+1,"Expected exactly one new renderer generation.");
        }
        return errors.ToArray();
    }
    private static Surface[] Capture(int pid)=>new[]{NativeTitle,Selector,Shield}.SelectMany(title=>Windows(pid,title,ManagedClass,Controller).Concat(Windows(pid,title,ManagedShield,Controller))).Distinct().OrderBy(w=>w.Pid).ThenBy(w=>w.Hwnd,StringComparer.Ordinal).ToArray();
    private static IEnumerable<Surface> NativeNodes(int pid,Surface[] windows)=>windows.Where(w=>w.Pid==pid&&w.Class=="TouchToys.Native.Overlay"&&(w.Title==NativeTitle||w.Title==Shield||w.Title==Selector));
    internal static bool MatchesInventory(int pid,NativeSettingsClient.GamepadPresentationSnapshot state,Surface[] windows,NativeSettingsClient.GamepadNodeInventory inventory){
        if(inventory.Header.Layout!=state.Header.Layout||inventory.Leased!=state.Leased||inventory.Visible!=state.Visible||
            inventory.Nodes.Count(n=>n.Key.Role==GamepadPresentationNodeRole.Control)!=state.Header.Count)return false;
        var actual=NativeNodes(pid,windows).Select(w=>(Role:w.Title==Shield?2:w.Title==Selector?1:0,w.Left,w.Top,Width:w.Right-w.Left,Height:w.Bottom-w.Top))
            .OrderBy(w=>w.Role).ThenBy(w=>w.Left).ThenBy(w=>w.Top).ThenBy(w=>w.Width).ThenBy(w=>w.Height);
        var reported=inventory.Nodes.Select(w=>(Role:(int)w.Key.Role,Left:w.X,Top:w.Y,w.Width,w.Height))
            .OrderBy(w=>w.Role).ThenBy(w=>w.Left).ThenBy(w=>w.Top).ThenBy(w=>w.Width).ThenBy(w=>w.Height);
        return actual.SequenceEqual(reported);
    }
    private static bool Managed(Surface w)=>w.Class.StartsWith(ManagedClass,StringComparison.Ordinal)||w.Class.StartsWith(ManagedShield,StringComparison.Ordinal);
    private static GamepadPresentationNodeRole Role(Surface w)=>w.Class.StartsWith(ManagedShield,StringComparison.Ordinal)?GamepadPresentationNodeRole.Shield:w.Title==ManagedSelectorTitle?GamepadPresentationNodeRole.Selector:GamepadPresentationNodeRole.Control;
    internal static bool MatchesObservation(Identity? host,Surface[] windows,NativeSettingsClient.GamepadObservation? observation){
        if(host==null||observation==null||observation.HostPid!=(uint)host.Pid)return false;
        var managed=windows.Where(Managed).ToArray();
        if(managed.Length!=observation.Windows.Length||managed.Any(w=>w.Pid!=host.Pid||!w.Visible))return false;
        return managed.All(w=>ulong.TryParse(w.Hwnd,System.Globalization.NumberStyles.HexNumber,null,out ulong hwnd)&&
            observation.Windows.Count(n=>n.Hwnd==hwnd&&n.Role==Role(w)&&n.Left==w.Left&&n.Top==w.Top&&n.Right==w.Right&&n.Bottom==w.Bottom)==1);
    }
    internal static string[] ValidateSwitch(Identity native,Identity? host,string original,string isolated,bool guard,
        NativeSettingsClient.GamepadPresentationSnapshot state,Surface[] windows,GamepadEvidence? previous,NativeSettingsClient.GamepadObservation? observation,Func<ulong,bool> exists){
        var errors=new List<string>();
        void Need(bool ok,string message){if(!ok)errors.Add(message);}
        Need(previous!=null&&previous.Phase is "leased" or "switched" or "glass" or "glass-switched" or "shared" or "shared-switched"&&previous.Failures.Length==0&&previous.Observation!=null,"Prior active generation evidence missing.");
        Need(state.Enabled&&state.Leased&&!state.Visible&&guard&&NativeNodes(native.Pid,windows).All(w=>!w.Visible),"Native lease/visibility mismatch.");
        Need(MatchesObservation(host,windows,observation),"Registered managed windows do not match independent HWND enumeration.");
        var controllers=windows.Where(w=>w.Title==Controller).ToArray();
        Need(host!=null&&controllers.Length==1&&controllers[0].Pid==host.Pid&&controllers[0].Visible,"Managed controller missing.");
        if(previous!=null){
            Need(Same(native,previous.Native)&&state.Header==previous.State.Header,"Original native layout or process changed.");
            Need(host!=null&&previous.Host!=null&&Same(host,previous.Host),"Presentation host changed.");
            Need(original==previous.OriginalHash&&isolated==previous.IsolatedHash&&original!="MISSING"&&isolated!="MISSING","Configuration changed.");
            var prior=NativeNodes(native.Pid,previous.Windows).OrderBy(w=>w.Hwnd).Select(w=>new{w.Hwnd,w.Left,w.Top,w.Right,w.Bottom});
            var current=NativeNodes(native.Pid,windows).OrderBy(w=>w.Hwnd).Select(w=>new{w.Hwnd,w.Left,w.Top,w.Right,w.Bottom});
            Need(prior.SequenceEqual(current),"Original native HWND set changed.");
            if(previous.Observation is { } before&&observation is { } after){
                Need(before.Generation!=uint.MaxValue&&after.Generation==before.Generation+1&&after.Layout!=before.Layout,"Expected exactly one new layout generation.");
                Need(before.Windows.All(w=>!exists(w.Hwnd)),"Old managed HWND survives or has been reused.");
            }
        }
        return errors.ToArray();
    }
    [System.Runtime.InteropServices.DllImport("user32.dll")] private static extern bool IsWindow(nint hwnd);
    internal static string[] Validate(string phase,Identity native,Identity? host,string original,string isolated,bool guard,
        NativeSettingsClient.GamepadPresentationSnapshot state,Surface[] windows,GamepadEvidence? previous,bool exited){
        var errors=new List<string>();
        void Need(bool ok,string text){if(!ok)errors.Add(text);}
        var nodes=NativeNodes(native.Pid,windows).ToArray();
        var managedNodes=windows.Where(w=>w.Class.StartsWith(ManagedClass,StringComparison.Ordinal)).ToArray();
        var controls=managedNodes.Where(w=>w.Title!=ManagedSelectorTitle).ToArray();
        var managedSelectors=managedNodes.Where(w=>w.Title==ManagedSelectorTitle).ToArray();
        var nativeSelectors=nodes.Where(w=>w.Title==Selector).ToArray();
        var managedShields=windows.Where(w=>w.Class.StartsWith(ManagedShield,StringComparison.Ordinal)).ToArray();
        var nativeShields=nodes.Where(w=>w.Title==Shield).ToArray();
        var controllers=windows.Where(w=>w.Title==Controller).ToArray();
        Need(state.Enabled&&state.Header.Count>=1&&state.Header.Count<=128&&nodes.Count(w=>w.Title==NativeTitle)==state.Header.Count,"Native control count or enabled state mismatch.");
        Need(nativeSelectors.Length<=1,"Duplicate native selector window.");
        Need(original!="MISSING"&&isolated!="MISSING"&&original.Length>0&&isolated.Length>0,"Configuration evidence missing.");
        Need(windows.Select(w=>w.Hwnd).Distinct().Count()==windows.Length,"Duplicate HWND evidence.");
        Need(nodes.Concat(managedNodes).Concat(managedShields).All(w=>w.Right>w.Left&&w.Bottom>w.Top),"Invalid control geometry.");
        if(phase=="leased"){
            Need(state.Leased&&!state.Visible&&guard&&nodes.All(w=>!w.Visible),"Native control visibility or lease mismatch.");
            Need(host!=null&&controls.Length==state.Header.Count&&controls.All(w=>w.Pid==host.Pid&&w.Visible),"Managed control window count, visibility or owner mismatch.");
            Need(host!=null&&managedSelectors.Length==nativeSelectors.Length&&managedSelectors.All(w=>w.Pid==host.Pid&&w.Visible),"Managed selector count/visibility/owner mismatch.");
            Need(nativeSelectors.Length==managedSelectors.Length&&nativeSelectors.Select(w=>(w.Left,w.Top,w.Right,w.Bottom)).SequenceEqual(managedSelectors.Select(w=>(w.Left,w.Top,w.Right,w.Bottom))),"Selector geometry changed.");
            Need(host!=null&&managedShields.Length==nativeShields.Length&&managedShields.All(w=>w.Pid==host.Pid&&w.Visible),"Managed shield count/visibility/owner mismatch.");
            var nativeRects=nativeShields.Select(w=>(w.Left,w.Top,w.Right,w.Bottom)).OrderBy(w=>w.Left).ThenBy(w=>w.Top).ThenBy(w=>w.Right).ThenBy(w=>w.Bottom);
            var managedRects=managedShields.Select(w=>(w.Left,w.Top,w.Right,w.Bottom)).OrderBy(w=>w.Left).ThenBy(w=>w.Top).ThenBy(w=>w.Right).ThenBy(w=>w.Bottom);
            Need(nativeRects.SequenceEqual(managedRects),"Shield geometry changed.");
            Need(host!=null&&controllers.Length==1&&controllers[0].Pid==host.Pid&&controllers[0].Visible,"Managed controller missing.");
        }else{
            Need(!state.Leased&&state.Visible&&!guard&&nodes.All(w=>w.Visible),"Native controls not visible or guard remains.");
            Need(host==null&&managedNodes.Length==0&&managedShields.Length==0&&controllers.Length==0,"Managed host remains.");
        }
        if(phase!="pre"){
            Need(previous!=null&&(phase=="leased"?previous.Phase=="pre":previous.Phase is "leased" or "switched" or "glass" or "glass-switched" or "shared" or "shared-switched")&&previous.Failures.Length==0,"Prior phase missing or invalid.");
            if(previous!=null){
                Need(Same(native,previous.Native)&&state.Header==previous.State.Header,"Native process or layout changed.");
                Need(original==previous.OriginalHash&&isolated==previous.IsolatedHash,"Configuration changed.");
                var prior=NativeNodes(native.Pid,previous.Windows).OrderBy(w=>w.Hwnd,StringComparer.Ordinal).Select(w=>new{w.Hwnd,w.Left,w.Top,w.Right,w.Bottom});
                var current=nodes.OrderBy(w=>w.Hwnd,StringComparer.Ordinal).Select(w=>new{w.Hwnd,w.Left,w.Top,w.Right,w.Bottom});
                Need(prior.SequenceEqual(current),"Native HWND identity or geometry changed.");
            }
            if(phase=="post")Need(previous?.Host!=null&&exited,"Actual prior host exit not confirmed.");
        }
        return errors.ToArray();
    }
    internal static async Task<int> RunAsync(string[] args){
        if(args.Length==2&&args[1]=="--help"){Console.WriteLine("--observe-gamepad pre <native-pid> | --observe-gamepad leased <native-pid> <pre.json> | --observe-gamepad switched <native-pid> <leased-or-switched.json> | --observe-gamepad post <native-pid> <leased-or-switched.json> | --observe-gamepad glass <native-pid> <pre.json> | --observe-gamepad glass-switched <native-pid> <glass.json> | --observe-gamepad glass-post <native-pid> <last-glass.json> | --observe-gamepad shared <native-pid> <pre.json> | --observe-gamepad shared-switched <native-pid> <last-shared.json> | --observe-gamepad shared-post <native-pid> <last-shared.json>");return 0;}
        if(args.Length is <3 or >4||args[1] is not ("pre" or "leased" or "switched" or "post" or "glass" or "glass-switched" or "glass-post" or "shared" or "shared-switched" or "shared-post")||!int.TryParse(args[2],out int pid)||pid<=0||(args[1]=="pre"?args.Length!=3:args.Length!=4)){Console.Error.WriteLine("Invalid Gamepad observation arguments.");return 2;}
        try{
            var phase=args[1];var previous=args.Length==4?JsonSerializer.Deserialize<GamepadEvidence>(File.ReadAllText(args[3]),Json):null;
            var native=ProcessIdentity(pid);var local=Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            var op=Path.Combine(local,"TouchAssistant","settings.json");var ip=Path.Combine(local,"TouchToysNativeDev","ManualTest","settings.json");
            var original=HashFile(op);var isolated=HashFile(ip);var client=new NativeSettingsClient(".ManualNativeTest");
            void Verify(NamedPipeClientStream p)=>VerifyPipeOwner(p,pid);
            var state=await client.QueryGamepadPresentationAsync(Verify);var inventory=await client.QueryGamepadNodesAsync(Verify);var windows=Capture(pid);
            var ids=windows.Where(w=>w.Class.StartsWith(ManagedClass,StringComparison.Ordinal)||w.Class.StartsWith(ManagedShield,StringComparison.Ordinal)).Select(w=>w.Pid).Distinct().ToArray();
            Identity? host=ids.Length==1?ProcessIdentity(ids[0]):null;var guard=GuardExists();
            var basePhase=phase is "glass" or "shared"?"leased":phase is "glass-switched" or "shared-switched"?"switched":phase is "glass-post" or "shared-post"?"post":phase;
            var observation=basePhase is "leased" or "switched"?await client.ObserveGamepadWindowsAsync(Verify):null;
            var failures=(basePhase=="switched"?ValidateSwitch(native,host,original,isolated,guard,state,windows,previous,observation,h=>IsWindow(unchecked((nint)h))):
                Validate(basePhase,native,host,original,isolated,guard,state,windows,previous,previous?.Host!=null&&Exited(previous.Host))).ToList();
            if(basePhase=="leased"&&(!MatchesObservation(host,windows,observation)||observation!.Generation!=1||observation.Layout!=state.Header.Layout))failures.Add("Initial registered generation does not match the original layout.");
            if(observation!=null){
                var later=await client.ObserveGamepadWindowsAsync(Verify);
                if(later.Generation!=observation.Generation||later.Layout!=observation.Layout||later.HostPid!=observation.HostPid||
                    !later.Windows.OrderBy(w=>w.Hwnd).SequenceEqual(observation.Windows.OrderBy(w=>w.Hwnd)))failures.Add("Registered generation changed during observation.");
            }
            if(!MatchesInventory(pid,state,windows,inventory))failures.Add("Typed native inventory does not match observed HWND geometry.");
            if(previous!=null&&(previous.Inventory==null||previous.Inventory.Header!=inventory.Header||!previous.Inventory.Nodes.SequenceEqual(inventory.Nodes)))failures.Add("Native inventory differs from prior phase.");
            var laterInventory=await client.QueryGamepadNodesAsync(Verify);
            if(laterInventory.Header!=inventory.Header||laterInventory.Visible!=inventory.Visible||laterInventory.Leased!=inventory.Leased||!laterInventory.Nodes.SequenceEqual(inventory.Nodes))failures.Add("Native node inventory changed during sample.");
            if(await client.QueryGamepadPresentationAsync(Verify)!=state||!Same(native,ProcessIdentity(pid))||guard!=GuardExists()||!windows.SequenceEqual(Capture(pid))||
                (host!=null&&!Same(host,ProcessIdentity(host.Pid)))||original!=HashFile(op)||isolated!=HashFile(ip))failures.Add("Observation changed; repeat while idle.");
            GamepadGlassEvidence? glass=null;GamepadSharedEvidence? shared=null;
            if(phase is "glass" or "glass-switched" or "glass-post"){
                glass=ReadGlass(await client.ObserveBallGlassAsync(Verify,gamepad:true),windows);
                failures.AddRange(ValidateGlass(phase,host,glass,previous,observation));
                var repeated=ReadGlass(await client.ObserveBallGlassAsync(Verify,gamepad:true),Capture(pid));
                if(repeated.Reservation!=glass.Reservation||repeated.CaptureClaim!=glass.CaptureClaim||!repeated.Nodes.SequenceEqual(glass.Nodes))failures.Add("Gamepad glass state changed during sample.");
            }
            if(phase is "shared" or "shared-switched" or "shared-post"){
                glass=ReadGlass(await client.ObserveBallGlassAsync(Verify,gamepad:true),windows);
                shared=ReadShared(await client.ObserveRoleSharedBackdropAsync(NativeSettingsClient.SharedObservationRole.Gamepad,Verify,checked((uint)(host?.Pid??previous?.Host?.Pid??0))),glass);
                failures.AddRange(ValidateShared(phase,host,glass,shared,previous,observation));
                var laterWindows=Capture(pid);
                var repeated=ReadGlass(await client.ObserveBallGlassAsync(Verify,gamepad:true),laterWindows);
                var repeatedShared=ReadShared(await client.ObserveRoleSharedBackdropAsync(NativeSettingsClient.SharedObservationRole.Gamepad,Verify,checked((uint)(host?.Pid??previous?.Host?.Pid??0))),repeated);
                if(observation!=null){
                    var later=await client.ObserveGamepadWindowsAsync(Verify);
                    if(later.Generation!=observation.Generation||later.Layout!=observation.Layout||later.HostPid!=observation.HostPid||
                        !later.Windows.OrderBy(w=>w.Hwnd).SequenceEqual(observation.Windows.OrderBy(w=>w.Hwnd)))failures.Add("Gamepad shared registered layout changed during sample.");
                }
                if(!SameGlass(glass,repeated)||!SameShared(shared,repeatedShared)||!windows.SequenceEqual(laterWindows)||
                    await client.QueryGamepadPresentationAsync(Verify)!=state||!Same(native,ProcessIdentity(pid))||
                    (host!=null&&!Same(host,ProcessIdentity(host.Pid)))||original!=HashFile(op)||isolated!=HashFile(ip)||guard!=GuardExists())
                    failures.Add("Gamepad shared state changed; repeat while idle.");
            }
            Console.WriteLine(JsonSerializer.Serialize(new GamepadEvidence(phase,DateTime.UtcNow,native,host,original,isolated,guard,state,windows,failures.ToArray(),inventory,observation,glass,shared),Json));
            return failures.Count==0?0:1;
        }catch(Exception error){Console.Error.WriteLine("Gamepad observation failed: "+error.Message);return 2;}
    }
    internal static void Test(Action<bool,string> check){
        var n=new Identity(1,1,null,0,0,0,0);var h=new Identity(2,2,null,0,0,0,0);
        var first=new Surface(1,"1","TouchToys.Native.Overlay",NativeTitle,true,0,0,180,180);
        var second=new Surface(1,"2","TouchToys.Native.Overlay",NativeTitle,true,200,0,272,72);
        var m1=new Surface(2,"3",ManagedClass+"fixture1","",true,0,0,180,180);
        var m2=new Surface(2,"4",ManagedClass+"fixture2","",true,200,0,272,72);
        var controller=new Surface(2,"5","fixture",Controller,true,0,0,100,100);
        var pre=new GamepadEvidence("pre",DateTime.UtcNow,n,null,"A","B",false,new(new(0,2),true,true,false),[first,second],[]);
        var leased=new GamepadEvidence("leased",DateTime.UtcNow,n,h,"A","B",true,pre.State with{Visible=false,Leased=true},[first with{Visible=false},second with{Visible=false},m1,m2,controller],[]);
        check(Validate("pre",n,null,"A","B",false,pre.State,pre.Windows,null,false).Length==0,"gamepad observer initial windows");
        check(Validate("leased",n,h,"A","B",true,leased.State,leased.Windows,pre,false).Length==0,"gamepad observer all controls exclusively visible");
        check(Validate("leased",n,h,"A","B",true,leased.State,[first,second with{Visible=false},m1,m2,controller],pre,false).Length>0,"gamepad observer rejects dual visibility");
        check(Validate("leased",n,h,"A","B",true,leased.State,[first with{Visible=false},second with{Visible=false},m1,controller],pre,false).Length>0,"gamepad observer rejects missing managed control");
        var nativeSelector=new Surface(1,"8","TouchToys.Native.Overlay",Selector,true,300,20,460,68);
        var managedSelector=new Surface(2,"9",ManagedClass+"selector",ManagedSelectorTitle,true,300,20,460,68);
        var selectorPre=pre with{Windows=[first,second,nativeSelector]};
        var selectorLeased=leased with{Windows=[first with{Visible=false},second with{Visible=false},nativeSelector with{Visible=false},m1,m2,managedSelector,controller]};
        check(Validate("pre",n,null,"A","B",false,pre.State,selectorPre.Windows,null,false).Length==0,"gamepad observer initial selector window");
        check(Validate("leased",n,h,"A","B",true,leased.State,selectorLeased.Windows,selectorPre,false).Length==0,"gamepad observer exclusive initial selector");
        check(Validate("leased",n,h,"A","B",true,leased.State,selectorLeased.Windows.Where(w=>w.Hwnd!="9").ToArray(),selectorPre,false).Length>0,"gamepad observer rejects missing selector");
        check(Validate("post",n,null,"A","B",false,pre.State,selectorPre.Windows,selectorLeased,true).Length==0,"gamepad observer restores initial selector HWND");
        var nativeShield=new Surface(1,"6","TouchToys.Native.Overlay",Shield,true,0,300,300,600);
        var managedShield=new Surface(2,"7",ManagedShield+"fixture","",true,0,300,300,600);
        var shieldPre=pre with{Windows=[first,second,nativeShield]};
        var shieldLeased=leased with{Windows=[first with{Visible=false},second with{Visible=false},nativeShield with{Visible=false},m1,m2,managedShield,controller]};
        check(Validate("pre",n,null,"A","B",false,pre.State,shieldPre.Windows,null,false).Length==0,"gamepad observer accepts fixed shield layout");
        check(Validate("leased",n,h,"A","B",true,leased.State,shieldLeased.Windows,shieldPre,false).Length==0,"gamepad observer exclusive shield visibility");
        check(Validate("leased",n,h,"A","B",true,leased.State,shieldLeased.Windows.Where(w=>w.Hwnd!="7").ToArray(),shieldPre,false).Length>0,"gamepad observer rejects absent managed shield");
        check(Validate("leased",n,h,"A","B",true,leased.State,shieldLeased.Windows.Select(w=>w.Hwnd=="7"?w with{Left=10}:w).ToArray(),shieldPre,false).Length>0,"gamepad observer rejects shifted shield rectangle");
        check(Validate("post",n,null,"A","B",false,pre.State,shieldPre.Windows,shieldLeased,true).Length==0,"gamepad observer exact shield restoration");
        check(Validate("post",n,null,"A","B",false,pre.State,pre.Windows,leased,true).Length==0,"gamepad observer same HWND restoration");
        check(Validate("post",n,null,"A","changed",false,pre.State,[first,second with{Hwnd="7"}],leased,false).Length>=3,"gamepad observer rejects changed HWND/hash/exit");
        check(Validate("post",n,null,"A","B",false,pre.State,[first,second with{Left=201}],leased,true).Length>0,"gamepad observer rejects geometry drift");
        var inventory=new NativeSettingsClient.GamepadNodeInventory(pre.State.Header,true,false,[
            new(new(GamepadPresentationNodeRole.Control,0,0),0,0,180,180,1),
            new(new(GamepadPresentationNodeRole.Control,1,1),200,0,72,72,1)]);
        check(MatchesInventory(1,pre.State,pre.Windows,inventory),"gamepad observer typed inventory matches actual HWND geometry");
        check(!MatchesInventory(1,pre.State,[first,second with{Left=201}],inventory),"gamepad observer typed geometry mismatch");
        check(!MatchesInventory(1,pre.State,pre.Windows,inventory with{Leased=true}),"gamepad observer typed visibility/lease mismatch");
        var selectorInventory=inventory with{Header=new(0,3),Nodes=[..inventory.Nodes,new(new(GamepadPresentationNodeRole.Selector,0,2),300,20,160,48,1)]};
        check(MatchesInventory(1,pre.State,selectorPre.Windows,selectorInventory),"gamepad typed selector inventory matches actual HWND");
        var oldObservation=new NativeSettingsClient.GamepadObservation(1,0,2,[
            new(3,GamepadPresentationNodeRole.Control,0,0,180,180),new(4,GamepadPresentationNodeRole.Control,200,0,272,72),new(9,GamepadPresentationNodeRole.Selector,300,20,460,68)]);
        var oldEvidence=selectorLeased with{Observation=oldObservation};
        var nextControl=m1 with{Hwnd="A"};var nextSelector=managedSelector with{Hwnd="B"};
        Surface[] nextWindows=[first with{Visible=false},second with{Visible=false},nativeSelector with{Visible=false},nextControl,nextSelector,controller];
        var nextObservation=new NativeSettingsClient.GamepadObservation(2,1,2,[
            new(10,GamepadPresentationNodeRole.Control,0,0,180,180),new(11,GamepadPresentationNodeRole.Selector,300,20,460,68)]);
        check(MatchesObservation(h,nextWindows,nextObservation),"gamepad registered switched HWND match");
        check(ValidateSwitch(n,h,"A","B",true,leased.State,nextWindows,oldEvidence,nextObservation,_=>false).Length==0,"gamepad observer one switched generation");
        check(ValidateSwitch(n,h,"A","B",true,leased.State,nextWindows,oldEvidence,nextObservation,handle=>handle==3).Length>0,"gamepad observer rejects old surviving HWND");
        check(ValidateSwitch(n,h,"A","B",true,leased.State,nextWindows,oldEvidence,nextObservation with{Generation=3},_=>false).Length>0,"gamepad observer rejects skipped generation");
        check(!MatchesObservation(h,nextWindows,nextObservation with{HostPid=3}),"gamepad observer rejects wrong registered owner");
        check(!MatchesObservation(h,nextWindows,nextObservation with{Windows=[nextObservation.Windows[0],nextObservation.Windows[1] with{Left=301}]}),"gamepad observer rejects registered geometry mismatch");
        var switchedEvidence=oldEvidence with{Phase="switched",Windows=nextWindows,Observation=nextObservation};
        check(Validate("post",n,null,"A","B",false,pre.State,selectorPre.Windows,switchedEvidence,true).Length==0,"gamepad observer restores original native set after switch");
        var shieldInventory=inventory with{Header=new(0,3),Nodes=[..inventory.Nodes,new(new(GamepadPresentationNodeRole.Shield,0,2),0,300,300,300,1)]};
        check(MatchesInventory(1,pre.State,shieldPre.Windows,shieldInventory),"gamepad typed shield inventory matches observed role and rect");
        check(!MatchesInventory(1,pre.State,shieldPre.Windows,shieldInventory with{Nodes=[..inventory.Nodes,new(new(GamepadPresentationNodeRole.Control,2,2),0,300,300,300,1)]}),"gamepad typed shield role mismatch rejected");
        var g1=new GlassNode("3",GamepadPresentationNodeRole.Control,true,false,true,true,true,1,1,false);
        var g2=g1 with{Hwnd="4"};
        var gsel=g1 with{Hwnd="9",Role=GamepadPresentationNodeRole.Selector};
        var gs=new GlassNode("7",GamepadPresentationNodeRole.Shield,true,true,false,false,false,0,0,true);
        var registered=oldObservation with{Windows=[..oldObservation.Windows,new(7,GamepadPresentationNodeRole.Shield,0,300,300,600)]};
        var glass=new GamepadGlassEvidence(new(2,true,true),true,[g1,g2,gsel,gs]);
        var initial=oldEvidence with{Phase="glass",Glass=glass,Observation=registered};
        check(ValidateGlass("glass",h,glass,null,registered).Length==0,"gamepad glass common frame and alpha-one shield");
        check(ValidateGlass("glass",h,glass with{Reservation=new(3,true,true)},null,registered).Length>0,"gamepad glass wrong reservation owner");
        check(ValidateGlass("glass",h,glass with{Nodes=[g1,g2 with{Presented=0},gsel,gs]},null,registered).Length>0,"gamepad glass missing current frame");
        check(ValidateGlass("glass",h,glass with{Nodes=[g1,g2 with{Attached=2,Presented=2},gsel,gs]},null,registered).Length>0,"gamepad glass rejects mixed generation");
        check(ValidateGlass("glass",h,glass with{Nodes=[g1,g2,gsel,gs with{AlphaOne=false}]},null,registered).Length>0,"gamepad glass shield alpha must be one");
        check(ValidateGlass("glass",h,glass with{Nodes=[g1,g2,gsel,gs with{Attached=1}]},null,registered).Length>0,"gamepad glass shield attachment refused");
        check(ValidateGlass("glass",h,glass with{Nodes=[g1,g2,gsel]},null,registered).Length>0,"gamepad glass rejects missing registered shield");
        var switchedGlass=glass with{Nodes=[g1 with{Hwnd="A",Attached=2,Presented=2},gsel with{Hwnd="B",Attached=2,Presented=2}]};
        check(ValidateGlass("glass-switched",h,switchedGlass,initial,nextObservation).Length==0,"gamepad glass next renderer generation");
        check(ValidateGlass("glass-switched",h,switchedGlass with{Nodes=switchedGlass.Nodes.Select(x=>x with{Attached=1,Presented=1}).ToArray()},initial,nextObservation).Length>0,"gamepad glass rejects unchanged renderer generation");
        check(ValidateGlass("glass-switched",h,switchedGlass with{Nodes=switchedGlass.Nodes.Select(x=>x with{Attached=3,Presented=3}).ToArray()},initial,nextObservation).Length>0,"gamepad glass rejects skipped renderer generation");
        var released=new GamepadGlassEvidence(new(0,false,false),true,[]);
        check(ValidateGlass("glass-post",null,released,initial,null).Length==0,"gamepad glass post allows native capture reacquisition");
        check(ValidateGlass("glass-post",null,released with{Reservation=new(2,false,true)},initial,null).Length>0,"gamepad glass post outstanding reservation");
        var sharedGlass=glass with{Reservation=new(0,false,false)};
        var shared=new GamepadSharedEvidence(new(2,7,true,true,true),[new("3",1,1,7,7),new("4",1,1,7,7),new("9",1,1,7,7),new("7",0,0,0,0)]);
        var priorShared=initial with{Phase="shared",Glass=sharedGlass,Shared=shared};
        check(ValidateShared("shared",h,sharedGlass,shared,null,registered).Length==0,"Gamepad shared current frame and complete input-ready inventory");
        check(ValidateShared("shared",h,glass,shared,null,registered).Length>0,"Gamepad shared refuses exclusive capture");
        check(ValidateShared("shared",h,sharedGlass,shared with{Demand=shared.Demand with{OwnerPid=3}},null,registered).Length>0,"Gamepad shared rejects wrong demand owner");
        check(ValidateShared("shared",h,sharedGlass,shared with{Demand=shared.Demand with{Published=false}},null,registered).Length>0,"Gamepad shared requires native publication");
        check(ValidateShared("shared",h,sharedGlass,shared with{Nodes=[shared.Nodes[0] with{Prepared=0},..shared.Nodes.Skip(1)]},null,registered).Length>0,"Gamepad shared missing preparation");
        check(ValidateShared("shared",h,sharedGlass,shared with{Nodes=[shared.Nodes[0] with{Bound=2},..shared.Nodes.Skip(1)]},null,registered).Length>0,"Gamepad shared wrong layout binding");
        check(ValidateShared("shared",h,sharedGlass,shared with{Nodes=[shared.Nodes[0] with{Presented=6},..shared.Nodes.Skip(1)]},null,registered).Length>0,"Gamepad shared stale frame");
        check(ValidateShared("shared",h,sharedGlass,shared with{Nodes=[shared.Nodes[0] with{InputReady=0},..shared.Nodes.Skip(1)]},null,registered).Length>0,"Gamepad shared requires first-frame input readiness");
        check(ValidateShared("shared",h,sharedGlass,shared with{Nodes=[..shared.Nodes.Take(3),shared.Nodes[3] with{InputReady=7}]},null,registered).Length>0,"Gamepad shared rejects shield renderer markers");
        check(ValidateShared("shared",h,sharedGlass with{Nodes=[g1,g2,gsel,gs with{AlphaOne=false}]},shared,null,registered).Length>0,"Gamepad shared requires alpha-one shield");
        var sharedNextGlass=switchedGlass with{Reservation=new(0,false,false)};
        var sharedNext=shared with{Nodes=[new("A",1,2,7,7),new("B",1,2,7,7)]};
        check(ValidateShared("shared-switched",h,sharedNextGlass,sharedNext,priorShared,nextObservation).Length==0,"Gamepad shared switch same channel and new composition");
        check(ValidateShared("shared-switched",h,sharedNextGlass,sharedNext with{Demand=shared.Demand with{Generation=8},Nodes=[new("A",1,2,8,8),new("B",1,2,8,8)]},priorShared,nextObservation).Length>0,"Gamepad shared switch rejects new GPU channel");
        check(ValidateShared("shared-switched",h,sharedNextGlass with{Nodes=sharedNextGlass.Nodes.Select(x=>x with{Attached=1,Presented=1}).ToArray()},sharedNext,priorShared,nextObservation).Length>0,"Gamepad shared switch rejects unchanged composition");
        check(ValidateSwitch(n,h,"A","B",true,leased.State,nextWindows,oldEvidence with{Phase="shared",Glass=sharedGlass,Shared=shared},nextObservation,_=>false).Length==0,"Gamepad shared switch base identity checks");
        check(ValidateSwitch(n,h,"A","B",true,leased.State,nextWindows,oldEvidence with{Phase="shared",Glass=sharedGlass,Shared=shared},nextObservation,x=>x==3).Length>0,"Gamepad shared switch rejects old HWND");
        var cleared=new GamepadSharedEvidence(new(0,0,false,false,false),[]);
        check(ValidateShared("shared-post",null,released,cleared,priorShared,null).Length==0,"Gamepad shared post releases exact demand");
        check(ValidateShared("shared-post",null,released,shared with{Demand=shared.Demand with{Live=false,LocalCapture=false},Nodes=[]},priorShared,null).Length>0,"Gamepad shared post rejects quarantined demand");
        check(Validate("post",n,null,"A","B",false,pre.State,selectorPre.Windows,oldEvidence with{Phase="shared",Shared=shared},true).Length==0,"Gamepad shared post exact process exit and restored native HWND");
    }
}
