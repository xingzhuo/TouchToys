using System.Text.Json;
using TouchAssistant.Native;
using static BallAcceptanceObserver;
using Role=TouchAssistant.Native.NativeSettingsClient.SharedObservationRole;

internal static class ParallelAcceptanceObserver {
    internal sealed record Peer(Role Role,Identity Host,NativeSettingsClient.SharedBackdropObservation Demand,Surface[] Windows);
    internal sealed record NativeOverlay(Role Role,Surface Window);
    internal sealed record Evidence(Identity Native,DateTime CapturedUtc,Peer[] Peers,string[] Failures,
        NativeSettingsClient.CaptureInventory? Capture=null,string? OriginalHash=null,string? IsolatedHash=null,
        NativeOverlay[]? NativeWindows=null,NativeOverlay[]? Baseline=null);
    private static readonly string[][] NativeTitles=[["TouchToys Native Ball"],["TouchToys Native Dial"],["TouchToys Native Pad"],
        ["TouchToys Native Ark","TouchToys Native Ark Bubble"],["TouchToys Native Gamepad Control","TouchToys Native Gamepad Selector","TouchToys Native Gamepad Shield"]];
    [System.Runtime.InteropServices.DllImport("user32.dll")] private static extern nint MonitorFromWindow(nint hwnd,uint flags);
    private static nint Monitor(Surface w)=>MonitorFromWindow(unchecked((nint)ulong.Parse(w.Hwnd,System.Globalization.NumberStyles.HexNumber)),0);
    private static NativeOverlay[] ReadNative(int pid)=>Enum.GetValues<Role>().SelectMany(r=>NativeTitles[(int)r].SelectMany(t=>
        Windows(pid,t,Prefixes[(int)r],Controllers[(int)r]).Where(w=>w.Pid==pid&&w.Title==t).Select(w=>new NativeOverlay(r,w))))
        .OrderBy(w=>w.Role).ThenBy(w=>w.Window.Hwnd,StringComparer.Ordinal).ToArray();
    internal static string[] ValidateResources(Evidence current,Evidence? previous){
        var errors=new List<string>();void Need(bool ok,string detail){if(!ok)errors.Add(detail);}
        var c=current.Capture;
        Need(c!=null,"Capture inventory missing.");
        if(c!=null){
            Need(c.ExternalOwner==0&&c.Channels==current.Peers.Length&&c.Active==c.Channels&&c.Demands==c.Channels,"Unexpected exclusive, retired or missing shared channel.");
            foreach(var r in Enum.GetValues<Role>())Need((c.Source(r)!=0)==current.Peers.Any(p=>p.Role==r),"Missing or unexpected source serial: "+r);
            Need(c.Channels==0?c.ReservedBytes==0:c.ReservedBytes>0,"Unexpected logical texture reservation.");
            if(previous?.Capture is {} old)foreach(var p in current.Peers.Where(p=>previous.Peers.Any(q=>q.Role==p.Role)))
                Need(c.Source(p.Role)==old.Source(p.Role),"Surviving capture source recreated: "+p.Role);
        }
        Need(!string.IsNullOrEmpty(current.OriginalHash)&&current.OriginalHash!="MISSING"&&!string.IsNullOrEmpty(current.IsolatedHash)&&current.IsolatedHash!="MISSING","Configuration hash missing.");
        if(previous!=null)Need(current.OriginalHash==previous.OriginalHash&&current.IsolatedHash==previous.IsolatedHash,"Configuration changed.");
        var baseline=current.Baseline;var windows=current.NativeWindows;
        Need(baseline!=null&&windows!=null,"Native baseline/window inventory missing.");
        if(baseline!=null&&windows!=null){
            Need(baseline.Length==windows.Length&&baseline.Select(w=>(w.Role,w.Window.Hwnd)).SequenceEqual(windows.Select(w=>(w.Role,w.Window.Hwnd))),"Native HWND identity changed.");
            foreach(var p in current.Peers)Need(baseline.Any(w=>w.Role==p.Role&&w.Window.Visible),"Native role was not visible at baseline: "+p.Role);
            foreach(var w in windows){
                var original=baseline.FirstOrDefault(x=>x.Role==w.Role&&x.Window.Hwnd==w.Window.Hwnd);
                if(original==null)continue;
                bool leased=current.Peers.Any(p=>p.Role==w.Role);
                Need(w.Window.Visible==(!leased&&original.Window.Visible),"Native visibility not restored or suppressed: "+w.Role);
                if(!leased)Need(w.Window==original.Window,"Restored native window geometry changed: "+w.Role);
            }
        }
        return errors.ToArray();
    }
    private static readonly JsonSerializerOptions Json=new(){WriteIndented=true};
    private static readonly string[] Prefixes=["TouchToys.Ball.Presentation.","TouchToys.VirtualDial.","TouchToys.Touchpad.","TouchToys.Ark.Presentation.","TouchToys.Gamepad."];
    private static readonly string[] Controllers=["TouchToys Native TEST - Leased ball presentation","TouchToys Native TEST - Leased Dial presentation","TouchToys Native TEST - Leased Pad presentation","TouchToys Native TEST - Leased Ark presentation","TouchToys Native TEST - Leased Gamepad presentation"];
    internal static bool Compatible(Surface a,Surface b,bool controllerA,bool controllerB)=>
        a.Right>a.Left&&a.Bottom>a.Top&&b.Right>b.Left&&b.Bottom>b.Top&&
        (controllerA&&controllerB||a.Right<=b.Left||b.Right<=a.Left||a.Bottom<=b.Top||b.Bottom<=a.Top);
    private static bool IsController(Peer p,Surface w)=>w.Title==Controllers[(int)p.Role];
    private static bool ValidDemand(Peer p)=>p.Demand.OwnerPid==(uint)p.Host.Pid&&p.Demand.Generation>0&&p.Demand.Live&&p.Demand.Published&&p.Demand.LocalCapture;
    internal static string[] Validate(Evidence current,Evidence? previous,Func<Identity,bool> exited){
        var errors=new List<string>();void Need(bool ok,string detail){if(!ok)errors.Add(detail);}
        Need(current.Peers.Select(p=>p.Role).Distinct().Count()==current.Peers.Length&&current.Peers.Select(p=>p.Host.Pid).Distinct().Count()==current.Peers.Length,"Duplicate role or process.");
        Need(current.Peers.Select(p=>p.Demand.Generation).Distinct().Count()==current.Peers.Length,"Duplicate channel generation.");
        Need(current.Peers.Length<=1||current.Peers.All(p=>p.Role!=Role.Gamepad),"Parallel Gamepad is not enabled.");
        foreach(var p in current.Peers){
            Need(ValidDemand(p),"Invalid live demand: "+p.Role);
            Need(p.Windows.All(w=>w.Pid==p.Host.Pid),"Wrong window PID: "+p.Role);
            Need(p.Windows.Count(w=>w.Visible&&IsController(p,w))==1,"Controller missing: "+p.Role);
            Need(p.Windows.Any(w=>w.Visible&&!IsController(p,w)),"Visible overlay missing: "+p.Role);
        }
        for(int i=0;i<current.Peers.Length;i++)for(int j=i+1;j<current.Peers.Length;j++){
            var a=current.Peers[i];var b=current.Peers[j];
            Need(a.Windows.Where(w=>w.Visible).All(x=>b.Windows.Where(w=>w.Visible).All(y=>Compatible(x,y,IsController(a,x),IsController(b,y)))),"Cross-role overlap: "+a.Role+"/"+b.Role);
        }
        if(previous!=null){
            Need(previous.Failures.Length==0&&Same(current.Native,previous.Native),"Prior evidence failed or native process changed.");
            foreach(var p in previous.Peers){
                var now=current.Peers.SingleOrDefault(x=>x.Role==p.Role);
                if(now==null)Need(exited(p.Host),"Removed role has not exited: "+p.Role);
                else Need(Same(now.Host,p.Host)&&now.Demand.Generation==p.Demand.Generation,"Surviving peer changed process or generation: "+p.Role);
            }
        }
        return errors.ToArray();
    }
    internal static async Task<int> RunAsync(string[] args){
        try{
            if(args.Length<4||!int.TryParse(args[1],out int nativePid)||nativePid<=0)throw new ArgumentException("Usage: --observe-parallel <native-pid> <output.json> <prior.json|-> [Ball=pid Dial=pid Pad=pid Ark=pid]");
            string output=args[2];Evidence? previous=args[3]=="-"?null:JsonSerializer.Deserialize<Evidence>(File.ReadAllText(args[3]),Json)??throw new IOException("Prior evidence unavailable.");
            var expected=new Dictionary<Role,int>();
            foreach(var arg in args.Skip(4)){
                var fields=arg.Split('=');
                if(fields.Length!=2||!Enum.TryParse<Role>(fields[0],true,out var role)||!Enum.IsDefined(role)||role==Role.Gamepad||
                    !int.TryParse(fields[1],out int pid)||pid<=0||pid==nativePid||!expected.TryAdd(role,pid))throw new ArgumentException("Invalid or duplicate expected role/PID: "+arg);
            }
            if(expected.Values.Distinct().Count()!=expected.Count)throw new ArgumentException("Duplicate host PID.");
            var native=ProcessIdentity(nativePid);var client=new NativeSettingsClient(".ManualNativeTest");
            void Verify(System.IO.Pipes.NamedPipeClientStream pipe)=>VerifyPipeOwner(pipe,nativePid);
            var peers=new List<Peer>();var errors=new List<string>();
            if(previous==null&&expected.Count!=0)throw new IOException("Empty baseline required before first shared peer.");
            var local=Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            var originalPath=Path.Combine(local,"TouchAssistant","settings.json");
            var isolatedPath=Path.Combine(local,"TouchToysNativeDev","ManualTest","settings.json");
            var originalHash=HashFile(originalPath);var isolatedHash=HashFile(isolatedPath);
            var capture=await client.ObserveCaptureInventoryAsync(Verify);
            var nativeWindows=ReadNative(nativePid);
            var empty=new NativeSettingsClient.SharedBackdropObservation(0,0,false,false,false);
            foreach(var role in Enum.GetValues<Role>()){
                int i=(int)role;bool active=expected.TryGetValue(role,out int pid);
                var windows=Windows(nativePid,"__parallel_unused_native__",Prefixes[i],Controllers[i]);
                var demand=await client.ObserveRoleSharedBackdropAsync(role,Verify,active?(uint)pid:0);
                bool guard=PresentationProcessGuard.Exists(PresentationProcessGuard.RoleName((PresentationGuardRole)i));
                if(!active){if(demand!=empty||guard||windows.Length!=0)errors.Add("Unexpected role demand, guard or window: "+role);continue;}
                var host=ProcessIdentity(pid);
                if(!guard||!PresentationProcessGuard.Exists(PresentationProcessGuard.SharedName)||!PresentationProcessGuard.Exists(PresentationProcessGuard.LegacyName))errors.Add("Shared guard missing: "+role);
                foreach(var w in windows.Where(w=>w.Visible)){
                    if(w.Title==Controllers[i]){if(!ReadArkSurface(w).Excluded)errors.Add("Controller is not excluded: "+role);continue;}
                    var shape=ReadArkSurface(w);
                    ulong marker=unchecked((ulong)ReadProperty(unchecked((nint)ulong.Parse(w.Hwnd,System.Globalization.NumberStyles.HexNumber)),$"TouchToys.Atrium.{role}.SharedPresent.v1"));
                    if(shape.Layered||!shape.Region||!shape.Excluded||marker!=demand.Generation||marker==0)errors.Add("Visible surface lacks exact excluded frame: "+role);
                }
                if(!Same(host,ProcessIdentity(pid))||demand!=await client.ObserveRoleSharedBackdropAsync(role,Verify,(uint)pid))errors.Add("Peer changed during observation: "+role);
                peers.Add(new(role,host,demand,windows));
            }
            if(!Same(native,ProcessIdentity(nativePid)))errors.Add("Native identity changed.");
            if(expected.Count==0&&PresentationProcessGuard.AnyExists())errors.Add("Final guard release not confirmed.");
            // Independently match actual visible overlay monitors to source serials.
            var monitorSources=new Dictionary<nint,ulong>();
            foreach(var p in peers){
                var monitors=p.Windows.Where(w=>w.Visible&&!IsController(p,w)).Select(Monitor).Distinct().ToArray();
                ulong serial=capture.Source(p.Role);
                if(monitors.Length!=1||monitors[0]==0||serial==0){errors.Add("Invalid overlay monitor/source: "+p.Role);continue;}
                if(monitorSources.TryGetValue(monitors[0],out ulong prior)&&prior!=serial)errors.Add("Same monitor uses different capture sources.");
                if(monitorSources.Any(e=>e.Key!=monitors[0]&&e.Value==serial))errors.Add("Different monitors report same capture source.");
                monitorSources[monitors[0]]=serial;
            }
            if(capture!=await client.ObserveCaptureInventoryAsync(Verify)||!nativeWindows.SequenceEqual(ReadNative(nativePid))||
                originalHash!=HashFile(originalPath)||isolatedHash!=HashFile(isolatedPath))errors.Add("Resource, native window or configuration evidence changed during observation.");
            var current=new Evidence(native,DateTime.UtcNow,peers.ToArray(),[],capture,originalHash,isolatedHash,nativeWindows,previous?.Baseline??nativeWindows);
            errors.AddRange(ValidateResources(current,previous));
            errors.AddRange(Validate(current,previous,Exited));
            current=current with{Failures=errors.ToArray()};
            File.WriteAllText(output,JsonSerializer.Serialize(current,Json));
            Console.WriteLine(JsonSerializer.Serialize(current,Json));return errors.Count==0?0:1;
        }catch(Exception e){Console.Error.WriteLine(e.Message);return 2;}
    }
    internal static void Test(Action<bool,string> check){
        var native=new Identity(1,10,"native",0,0,0,0);
        var a=new Identity(2,20,"host",0,0,0,0);var b=new Identity(3,30,"host",0,0,0,0);
        Surface Node(int pid,string title,int left,int right)=>new(pid,pid.ToString(),"fixture",title,true,left,0,right,20);
        var pa=new Peer(Role.Ball,a,new(2,8,true,true,true),[Node(2,"Ball",0,20),Node(2,Controllers[0],100,120)]);
        var pb=new Peer(Role.Dial,b,new(3,9,true,true,true),[Node(3,"Dial",20,40),Node(3,Controllers[1],100,120)]);
        var prior=new Evidence(native,DateTime.UtcNow,[pa,pb],[]);
        check(Validate(prior,null,_=>false).Length==0,"parallel observer exact distinct peers");
        var nativeBall=new NativeOverlay(Role.Ball,Node(1,"native ball",0,20));
        var nativeDial=new NativeOverlay(Role.Dial,Node(1,"native dial",20,40) with{Hwnd="11"});
        NativeOverlay[] baseline=[nativeBall,nativeDial];
        var captured=prior with{Capture=new(1,2,2,2,0,16588800,3,3,0,0,0),OriginalHash="A",IsolatedHash="B",Baseline=baseline,
            NativeWindows=[nativeBall with{Window=nativeBall.Window with{Visible=false}},nativeDial with{Window=nativeDial.Window with{Visible=false}}]};
        check(ValidateResources(captured,null).Length==0,"parallel resource source count and suppressed native HWND proof");
        var retired=captured with{Capture=captured.Capture! with{Active=1}};
        check(ValidateResources(retired,null).Length>0,"parallel resource quarantined channel refused");
        var restored=captured with{Peers=[pb],Capture=new(1,1,1,1,0,8294400,0,3,0,0,0),
            NativeWindows=[nativeBall,nativeDial with{Window=nativeDial.Window with{Visible=false}}]};
        check(ValidateResources(restored,captured).Length==0,"parallel resource survivor source and native restoration");
        check(ValidateResources(restored with{IsolatedHash="C"},captured).Length>0,"parallel config mutation refused");
        check(ValidateResources(restored with{Capture=restored.Capture! with{Dial=4}},captured).Length>0,"parallel recreated source refused");
        var overlap=pb with{Windows=[Node(3,"Dial",19,40),Node(3,Controllers[1],100,120)]};
        check(Validate(prior with{Peers=[pa,overlap]},null,_=>false).Length>0,"parallel observer overlap rejected");
        var survivor=prior with{Peers=[pb]};
        check(Validate(survivor,prior,p=>Same(p,a)).Length==0&&Validate(survivor,prior,_=>false).Length>0,"parallel observer exact removed host exit");
        var stale=pb with{Demand=pb.Demand with{Generation=10}};
        check(Validate(survivor with{Peers=[stale]},prior,p=>Same(p,a)).Length>0,"parallel observer surviving generation must match");
        check(Validate(prior with{Peers=[pa,pb with{Demand=pb.Demand with{Generation=8}}]},null,_=>false).Length>0,"parallel observer duplicate generation refused");
    }
}
