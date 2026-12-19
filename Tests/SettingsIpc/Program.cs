using System.Diagnostics;
using System.Text;
using System.Text.Json.Nodes;
using TouchAssistant.Native;
using TouchAssistant.Models;

if(args.Length==3&&args[0]=="--shared-guard-fixture"&&args[1].StartsWith(".test-",StringComparison.Ordinal)&&Guid.TryParseExact(args[1][6..],"N",out _)&&Enum.TryParse<PresentationGuardRole>(args[2],out var fixtureRole)){
    var pair=PresentationProcessGuard.AcquireShared(fixtureRole,args[1]);var proof=pair.Proof;
    Console.WriteLine($"{proof.Legacy} {proof.Mode} {proof.Role}");
    Environment.ExitCode=Console.ReadLine()=="EXIT"?0:2;
    GC.KeepAlive(pair);return;
}
if(args.Length==2&&args[0]=="--guard-fixture"&&args[1].StartsWith(".test-",StringComparison.Ordinal)&&Guid.TryParseExact(args[1][6..],"N",out _)){
    var pair=PresentationProcessGuard.Acquire(PresentationGuardRole.Gamepad,args[1]);
    Console.WriteLine("READY");
    Environment.ExitCode=Console.ReadLine()=="EXIT"?0:2;
    GC.KeepAlive(pair); // deliberately no Dispose; process exit closes handles
    return;
}
if(args.Length>0&&args[0]=="--show-dial-acceptance"){
    Environment.ExitCode=await DialAcceptanceObserver.ShowAsync(args);
    return;
}
if(args.Length>0&&args[0]=="--observe-center-dial"){
    if(args.Length!=2||!int.TryParse(args[1],out int ownerPid)||ownerPid<=0){Console.Error.WriteLine("Expected --observe-center-dial <native-pid>");Environment.ExitCode=2;return;}
    try{
        var before=BallAcceptanceObserver.ProcessIdentity(ownerPid);
        var observer=new NativeSettingsClient(".ManualNativeTest");
        var stage=await observer.QueryCenterDialHandoffAsync(pipe=>BallAcceptanceObserver.VerifyPipeOwner(pipe,ownerPid));
        if(!BallAcceptanceObserver.Same(before,BallAcceptanceObserver.ProcessIdentity(ownerPid)))throw new IOException("Native owner changed.");
        string[] stages={"None","Queued","Applied","Denied","Expired","Cancelled","WrongOwner","VisibleCenter","Unsafe"};
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(new{Native=before,Stage=stages[stage],Code=stage}));
        Environment.ExitCode=stage==2?0:1;
    }catch(Exception error){Console.Error.WriteLine(error.Message);Environment.ExitCode=2;}
    return;
}
if(args.Length>0&&args[0]=="--prepare-parallel"){Environment.ExitCode=await PrepareParallelAcceptance.RunAsync(args);return;}
if(args.Length>0&&args[0]=="--observe-shared-attempt"){
    try{
        if(args.Length!=2||!int.TryParse(args[1],out int pid)||pid<=0)throw new ArgumentException("--observe-shared-attempt <native-pid>");
        var owner=BallAcceptanceObserver.ProcessIdentity(pid);
        var client=new NativeSettingsClient(".ManualNativeTest");
        var attempts=await client.ObserveSharedAttemptsAsync(pipe=>BallAcceptanceObserver.VerifyPipeOwner(pipe,pid));
        if(!BallAcceptanceObserver.Same(owner,BallAcceptanceObserver.ProcessIdentity(pid)))throw new IOException("Native owner changed.");
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(attempts.Select((a,i)=>new{Role=((NativeSettingsClient.SharedObservationRole)i).ToString(),a.Pid,Stage=a.Stage.ToString()})));
        Environment.ExitCode=0;
    }catch(Exception e){Console.Error.WriteLine(e.Message);Environment.ExitCode=2;}
    return;
}
if(args.Length>0&&args[0]=="--observe-parallel"){Environment.ExitCode=await ParallelAcceptanceObserver.RunAsync(args);return;}
if(args.Length>0&&args[0]=="--observe-gamepad"){
    Environment.ExitCode=await GamepadAcceptanceObserver.RunAsync(args);
    return;
}
if(args.Length>0&&args[0]=="--observe-ark"){
    Environment.ExitCode=await ArkAcceptanceObserver.RunAsync(args);
    return;
}
if(args.Length>0&&args[0]=="--observe-pad"){
    Environment.ExitCode=await PadAcceptanceObserver.RunAsync(args);
    return;
}
if(args.Length>0&&args[0]=="--observe-dial"){
    Environment.ExitCode=await DialAcceptanceObserver.RunAsync(args);
    return;
}
if(args.Length>0&&args[0]=="--observe-ball"){
    Environment.ExitCode=await BallAcceptanceObserver.RunAsync(args);
    return;
}
if(args.Length==2&&args[0]=="--export-defaults"){
    // Developer-only export. No SettingsStore or actual user settings access.
    var defaults=new Settings();defaults.Normalize();
    File.WriteAllText(args[1],System.Text.Json.JsonSerializer.Serialize(defaults,new System.Text.Json.JsonSerializerOptions{WriteIndented=true})+"\n",new UTF8Encoding(false));
    return;
}
if(args.Length==1&&args[0]=="--writer-fence"){
    // Actual isolated writer lease: timeout and reentrant retirement cannot
    // release the file while an admitted Save callback is still active.
    var writerDir=Path.Combine(Path.GetTempPath(),"TouchToys.WriterFence."+Guid.NewGuid().ToString("N"));
    try{
        using var writerStore=new SettingsStore(writerDir,false,true);
        using var writeEntered=new ManualResetEventSlim();using var writeRelease=new ManualResetEventSlim();
        bool reentrantResult=true;
        writerStore.Changed+=()=>{reentrantResult=writerStore.StopForHostExit(true,25);writeEntered.Set();writeRelease.Wait();};
        writerStore.Value.BallSize=92;
        var writing=Task.Run(writerStore.Save);
        try{
            Check(writeEntered.Wait(2000),"writer callback entered");
            Check(!reentrantResult&&!writerStore.StopForHostExit(true,25),"reentrant and busy retirement denied");
            bool held=false;try{using var other=new FileStream(Path.Combine(writerDir,"settings.json.writer.lock"),FileMode.Open,FileAccess.ReadWrite,FileShare.None);}catch(IOException){held=true;}
            Check(held,"writer retained until active transaction done");
            foreach(Action late in new Action[]{writerStore.Save,()=>writerStore.RestoreDefaults(),()=>writerStore.Import(new Settings())}){
                bool refused=false;try{late();}catch(ObjectDisposedException){refused=true;}Check(refused,"late write refused");
            }
        }finally{writeRelease.Set();}
        Check(writing.Wait(2000),"admitted write completed");
        Check(writerStore.CloseWrites(),"closed writes confirmed with exclusive owner retained");
        Check(writerStore.StopForHostExit(true),"writer released after quiescence");
        using(var other=new FileStream(Path.Combine(writerDir,"settings.json.writer.lock"),FileMode.Open,FileAccess.ReadWrite,FileShare.None)){}
        using var readback=new SettingsStore(writerDir);
        Check(readback.Value.BallSize==92,"retired writer's persisted settings unchanged");
    }finally{if(Directory.Exists(writerDir))Directory.Delete(writerDir,true);}
    Console.WriteLine("PASS: settings write fence, reentrant/timeout retention, late Save/Import/Restore refusal, exclusive release and readback.");
    return;
}
if(args.Length!=2)throw new ArgumentException("Expected native test executable and fixture");
var folder=Directory.CreateTempSubdirectory("TouchToys-Ipc-");
var suffix=".managed-test-"+Guid.NewGuid().ToString("N");
Process? server=null;
void Check(bool ok,string message){if(!ok)throw new Exception(message);Console.WriteLine("PASS "+message);}
try{
    var materials=new Settings{PanelMaterial=PanelMaterial.LiquidGlass};
    Check(materials.AtriumFor("ControlCenter")==null&&materials.AtriumFor("Stage")==null,"global material is not explicit Atrium opt-in");
    materials.PanelMaterials["ControlCenter"]=PanelMaterial.LiquidGlass;
    materials.PanelMaterials["Stage"]=PanelMaterial.Mica;
    materials.PanelMaterials["Touch"]=PanelMaterial.CustomGlass;
    Check(materials.AtriumFor("ControlCenter")==PanelMaterial.LiquidGlass&&materials.AtriumFor("Stage")==null&&materials.AtriumFor("Touch")==null,"Atrium scope limited to explicit two panels");
    Check(materials.MaterialChoiceFor("ControlCenter",true)==PanelMaterial.LiquidGlass&&materials.MaterialChoiceFor("ControlCenter",false)==PanelMaterial.Acrylic&&
        materials.MaterialChoiceFor("Touch",true)==PanelMaterial.Acrylic,"only available scoped Atrium appears in selector");
    materials.PanelMaterials["Stage"]=PanelMaterial.FrostedGlass;
    Check(materials.AtriumFor("Stage")==PanelMaterial.FrostedGlass&&materials.MaterialFor("Stage")==PanelMaterial.Acrylic,"old explicit glass selection retained with honest acrylic fallback pending renderer");
    Check(materials.MaterialChoiceFor("Stage",true)==PanelMaterial.FrostedGlass&&materials.AtriumFor("Stage")==PanelMaterial.FrostedGlass,"independent frosted preset is displayed without rewriting");
    materials.PanelMaterials["Stage"]=PanelMaterial.CustomGlass;
    Check(materials.MaterialChoiceFor("Stage",true)==PanelMaterial.CustomGlass&&materials.MaterialChoiceFor("Stage",false)==PanelMaterial.Acrylic,"custom preset independently selectable and fallback preserved");
    materials.PanelMaterials["Stage"]=PanelMaterial.FrostedGlass;
    Check(!TouchAssistant.Core.TabletModePolicy.Paused(false,0,1)&&
        TouchAssistant.Core.TabletModePolicy.Paused(true,0,0)&&
        TouchAssistant.Core.TabletModePolicy.Paused(true,0x81,1)&&
        !TouchAssistant.Core.TabletModePolicy.Paused(true,0x81,0),"tablet-only gate default/unknown/laptop/slate");
    {
        var mode=System.Runtime.GCLatencyMode.Interactive;int writes=0;
        var scope=new TouchAssistant.Core.TouchGcLatency(()=>mode,value=>{mode=value;writes++;});
        scope.Enter();scope.Enter();
        Check(mode==System.Runtime.GCLatencyMode.SustainedLowLatency&&writes==1,"touch sequence acquires GC latency once");
        scope.Exit();scope.Exit();
        Check(mode==System.Runtime.GCLatencyMode.Interactive&&writes==2,"idle restores original GC latency once");
        mode=System.Runtime.GCLatencyMode.NoGCRegion;scope.Enter();scope.Exit();
        Check(mode==System.Runtime.GCLatencyMode.NoGCRegion&&writes==2,"existing no-GC region untouched");
        mode=System.Runtime.GCLatencyMode.SustainedLowLatency;scope.Enter();scope.Exit();
        Check(writes==2&&mode==System.Runtime.GCLatencyMode.SustainedLowLatency,"existing low latency owner preserved");
        mode=System.Runtime.GCLatencyMode.Batch;scope.Enter();mode=System.Runtime.GCLatencyMode.Interactive;scope.Exit();
        Check(writes==3&&mode==System.Runtime.GCLatencyMode.Interactive,"externally changed GC mode not overwritten");
    }
    materials.PanelMaterials["ControlCenter"]=PanelMaterial.Solid;
    Check(materials.AtriumFor("ControlCenter")==null&&materials.MaterialFor("ControlCenter")==PanelMaterial.Solid,"ordinary material choice does not request Atrium");
    BallAcceptanceObserver.Test(Check);
    ParallelAcceptanceObserver.Test(Check);
    var guardSuffix=".test-"+Guid.NewGuid().ToString("N");
    Check(!PresentationProcessGuard.AnyExists(guardSuffix),"isolated process guard initially absent");
    foreach(var role in Enum.GetValues<PresentationGuardRole>()){
        using(var pair=PresentationProcessGuard.Acquire(role,guardSuffix)){
            Check(PresentationProcessGuard.Exists(PresentationProcessGuard.LegacyName+guardSuffix)&&
                PresentationProcessGuard.Exists(PresentationProcessGuard.RoleName(role)+guardSuffix)&&
                Enum.GetValues<PresentationGuardRole>().Where(r=>r!=role).All(r=>!PresentationProcessGuard.Exists(PresentationProcessGuard.RoleName(r)+guardSuffix)),
                "guard exact role and legacy compatibility "+role);
            bool rejected=false;
            try{using var duplicate=PresentationProcessGuard.Acquire(role,guardSuffix);}
            catch(IOException){rejected=true;}
            Check(rejected,"guard duplicate exclusive attempt rejected "+role);
        }
        Check(!PresentationProcessGuard.AnyExists(guardSuffix),"isolated guard pair released "+role);
    }
    using(var orphan=new EventWaitHandle(false,EventResetMode.ManualReset,PresentationProcessGuard.RoleName(PresentationGuardRole.Dial)+guardSuffix)){
        Check(PresentationProcessGuard.AnyExists(guardSuffix),"observer detects role-only orphan");
        bool rejected=false;
        try{using var collision=PresentationProcessGuard.Acquire(PresentationGuardRole.Dial,guardSuffix);}
        catch(IOException){rejected=true;}
        Check(rejected&&!PresentationProcessGuard.Exists(PresentationProcessGuard.LegacyName+guardSuffix),"role collision rolls back ungranted legacy guard");
    }
    Check(!PresentationProcessGuard.AnyExists(guardSuffix),"isolated guard names released");
    using(var wrongType=new Mutex(false,PresentationProcessGuard.RoleName(PresentationGuardRole.Pad)+guardSuffix))
        Check(PresentationProcessGuard.AnyExists(guardSuffix),"observer fails closed on incompatible named object");
    var guardStart=new ProcessStartInfo(Environment.ProcessPath!){UseShellExecute=false,RedirectStandardInput=true,RedirectStandardOutput=true,CreateNoWindow=true};
    if(string.Equals(Path.GetFileNameWithoutExtension(Environment.ProcessPath),"dotnet",StringComparison.OrdinalIgnoreCase))
        guardStart.ArgumentList.Add(typeof(PresentationProcessGuard).Assembly.Location);
    guardStart.ArgumentList.Add("--guard-fixture");guardStart.ArgumentList.Add(guardSuffix);
    using(var guardChild=Process.Start(guardStart)??throw new IOException("Guard fixture start failed")){
        try{
            Check(await guardChild.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(5))=="READY","independent guard host ready");
            Check(PresentationProcessGuard.Exists(PresentationProcessGuard.LegacyName+guardSuffix)&&
                PresentationProcessGuard.Exists(PresentationProcessGuard.RoleName(PresentationGuardRole.Gamepad)+guardSuffix)&&
                !guardChild.HasExited,"independent live host retains both guards");
            await guardChild.StandardInput.WriteLineAsync("EXIT");
            await guardChild.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5));
            var guardDeadline=Stopwatch.StartNew();
            while(PresentationProcessGuard.AnyExists(guardSuffix)&&guardDeadline.ElapsedMilliseconds<1000)await Task.Delay(25);
            Console.WriteLine($"guard fixture exit={guardChild.ExitCode} releaseCheckMs={guardDeadline.ElapsedMilliseconds} legacy={PresentationProcessGuard.Exists(PresentationProcessGuard.LegacyName+guardSuffix)} role={PresentationProcessGuard.Exists(PresentationProcessGuard.RoleName(PresentationGuardRole.Gamepad)+guardSuffix)}");
            Check(guardChild.ExitCode==0&&!PresentationProcessGuard.AnyExists(guardSuffix),"actual independent host exit releases both guards");
        }finally{guardChild.StandardInput.Close();}
    }
    using(var exclusive=PresentationProcessGuard.Acquire(PresentationGuardRole.Ball,guardSuffix)){
        bool sharedDenied=false;try{using var bad=PresentationProcessGuard.AcquireShared(PresentationGuardRole.Dial,guardSuffix);}catch(IOException){sharedDenied=true;}
        Check(sharedDenied&&!PresentationProcessGuard.Exists(PresentationProcessGuard.SharedName+guardSuffix),"shared guard rejects legacy exclusive owner");
    }
    using(var orphanMode=new EventWaitHandle(false,EventResetMode.ManualReset,PresentationProcessGuard.SharedName+guardSuffix)){
        bool orphanDenied=false,legacyDenied=false;
        try{using var bad=PresentationProcessGuard.AcquireShared(PresentationGuardRole.Dial,guardSuffix);}catch(IOException){orphanDenied=true;}
        try{using var bad=PresentationProcessGuard.Acquire(PresentationGuardRole.Ball,guardSuffix);}catch(IOException){legacyDenied=true;}
        Check(orphanDenied&&legacyDenied&&!PresentationProcessGuard.Exists(PresentationProcessGuard.LegacyName+guardSuffix),"orphan shared marker blocks both modes without leaking sentinel");
    }
    Process StartShared(PresentationGuardRole r){
        var start=new ProcessStartInfo(Environment.ProcessPath!){UseShellExecute=false,RedirectStandardInput=true,RedirectStandardOutput=true,CreateNoWindow=true};
        if(string.Equals(Path.GetFileNameWithoutExtension(Environment.ProcessPath),"dotnet",StringComparison.OrdinalIgnoreCase))
            start.ArgumentList.Add(typeof(PresentationProcessGuard).Assembly.Location);
        start.ArgumentList.Add("--shared-guard-fixture");start.ArgumentList.Add(guardSuffix);start.ArgumentList.Add(r.ToString());
        return Process.Start(start)??throw new IOException("Shared guard fixture failed");
    }
    using(var firstGuard=StartShared(PresentationGuardRole.Ball)){
        try{
            var a=(await firstGuard.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(5)))?.Split(' ')??[];
            Check(a.Length==3&&!firstGuard.HasExited,"shared first real peer ready");
            using(var secondGuard=StartShared(PresentationGuardRole.Dial)){
                try{
                    var b=(await secondGuard.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(5)))?.Split(' ')??[];
                    Check(b.Length==3&&!secondGuard.HasExited,"shared second real peer ready");
                    bool duplicate=false,exclusiveDenied=false;
                    try{using var bad=PresentationProcessGuard.AcquireShared(PresentationGuardRole.Ball,guardSuffix);}catch(IOException){duplicate=true;}
                    try{using var bad=PresentationProcessGuard.Acquire(PresentationGuardRole.Pad,guardSuffix);}catch(IOException){exclusiveDenied=true;}
                    Check(duplicate&&exclusiveDenied,"shared peers reject duplicate role and old exclusive acquire");
                    var verify=new ProcessStartInfo(args[0]){UseShellExecute=false,RedirectStandardOutput=true,CreateNoWindow=true};
                    foreach(var arg in new[]{"--shared-guard-pair",guardSuffix,firstGuard.Id.ToString()}.Concat(a).Concat(new[]{secondGuard.Id.ToString()}).Concat(b))verify.ArgumentList.Add(arg);
                    using(var verifier=Process.Start(verify)??throw new IOException("Shared verifier failed")){
                        var output=await verifier.StandardOutput.ReadToEndAsync().WaitAsync(TimeSpan.FromSeconds(10));
                        await verifier.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5));
                        Check(verifier.ExitCode==0,"native exact cross-process guard verification: "+output.Trim());
                    }
                    await firstGuard.StandardInput.WriteLineAsync("EXIT");await firstGuard.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5));
                    var deadline=Stopwatch.StartNew();while(PresentationProcessGuard.Exists(PresentationProcessGuard.RoleName(PresentationGuardRole.Ball)+guardSuffix)&&deadline.ElapsedMilliseconds<1000)await Task.Delay(25);
                    Check(firstGuard.ExitCode==0&&!PresentationProcessGuard.Exists(PresentationProcessGuard.RoleName(PresentationGuardRole.Ball)+guardSuffix)&&
                        PresentationProcessGuard.Exists(PresentationProcessGuard.LegacyName+guardSuffix)&&PresentationProcessGuard.Exists(PresentationProcessGuard.SharedName+guardSuffix)&&
                        PresentationProcessGuard.Exists(PresentationProcessGuard.RoleName(PresentationGuardRole.Dial)+guardSuffix)&&!secondGuard.HasExited,
                        "shared first exit preserves second peer and old restart sentinel");
                    await secondGuard.StandardInput.WriteLineAsync("EXIT");await secondGuard.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5));
                    deadline.Restart();while(PresentationProcessGuard.AnyExists(guardSuffix)&&deadline.ElapsedMilliseconds<1000)await Task.Delay(25);
                    Check(secondGuard.ExitCode==0&&!PresentationProcessGuard.AnyExists(guardSuffix),"last shared host exit releases all guards");
                }finally{secondGuard.StandardInput.Close();}
            }
        }finally{firstGuard.StandardInput.Close();}
    }
    bool Resume(bool reserved=true,bool live=true,bool disabled=false,bool failed=false,bool changing=false,bool hidden=false,bool pressed=false,bool moving=false,bool wheel=false,double progress=0,double visibility=1,double summon=1,bool idle=true,bool geometry=true)
        =>BallGlassReentry.CanResume(reserved,live,disabled,failed,changing,hidden,pressed,moving,wheel,progress,visibility,summon,idle,geometry);
    Check(Resume(),"glass reentry after fully settled wheel");
    Check(!Resume(wheel:true)&&!Resume(progress:.01),"glass reentry waits for wheel close animation");
    Check(!Resume(pressed:true)&&!Resume(moving:true)&&!Resume(idle:false),"glass reentry waits for physical and native contact release");
    Check(!Resume(visibility:.99)&&!Resume(summon:.99)&&!Resume(hidden:true),"glass reentry waits for visible settled body");
    Check(!Resume(geometry:false)&&!Resume(changing:true),"glass reentry rejects unsupported geometry and transition");
    Check(!Resume(reserved:false)&&!Resume(live:false),"glass reentry requires live reservation");
    Check(!Resume(disabled:true)&&!Resume(failed:true),"glass reentry never retries clean denial or uncertain release");
    DialAcceptanceObserver.Test(Check);
    PadAcceptanceObserver.Test(Check);
    Check(System.Runtime.InteropServices.Marshal.SizeOf<GamepadGlassGeometry>()==32,"gamepad glass shape 32-byte native ABI");
    var gamepadForeground=new GamepadGlassForegroundKey(120,120,120,120,1,false,-1,0,0);
    Check(gamepadForeground==new GamepadGlassForegroundKey(120,120,120,120,1,false,-1,0,0),"gamepad glass unchanged foreground key");
    Check(gamepadForeground!=gamepadForeground with{Pressed=true}&&gamepadForeground!=gamepadForeground with{Direction=2},"gamepad foreground invalidates press and direction");
    Check(gamepadForeground!=gamepadForeground with{Dx=1}&&gamepadForeground!=gamepadForeground with{Dy=1},"gamepad foreground invalidates thumb movement");
    Check(gamepadForeground!=gamepadForeground with{Width=180,Height=180,Scale=1.5}&&gamepadForeground!=gamepadForeground with{WidthDip=121},"gamepad foreground invalidates physical and DIP geometry");
    Check(GamepadGlassGeometry.Eligible(8,false)&&GamepadGlassGeometry.Eligible(7,true)&&!GamepadGlassGeometry.Eligible(8,true)&&!GamepadGlassGeometry.Eligible(0,false),"gamepad glass respects eight visual surfaces budget");
    Check(GamepadGlassGeometry.TryCreate(160,48,1,160,48,8,.6,GamepadGlassGeometry.BodyKind.Rounded,out var selectorGlass)&&selectorGlass.Left==2&&selectorGlass.Right==158&&selectorGlass.Bottom==46&&selectorGlass.Radius==8,"gamepad selector original body geometry");
    Check(GamepadGlassGeometry.TryCreate(100,60,1.5,150,90,8,1,GamepadGlassGeometry.BodyKind.Ellipse,out var ellipseGlass)&&ellipseGlass.Left==3&&ellipseGlass.Right==147&&ellipseGlass.Bottom==87&&ellipseGlass.Radius==0,"gamepad ellipse physical geometry");
    Check(GamepadGlassGeometry.TryCreate(120,120,1,120,120,12,1,GamepadGlassGeometry.BodyKind.DPad,out var crossGlass)&&crossGlass.Left==2&&crossGlass.Right==118&&crossGlass.Radius==12,"gamepad cross preserves original tip radius");
    Check(!GamepadGlassGeometry.TryCreate(120,100,1,120,100,12,1,GamepadGlassGeometry.BodyKind.DPad,out _),"gamepad refuses non-square original D-pad");
    Check(!GamepadGlassGeometry.TryCreate(160,48,2,100,48,8,1,GamepadGlassGeometry.BodyKind.Rounded,out _)&&!GamepadGlassGeometry.TryCreate(600,600,8,4800,4800,8,1,GamepadGlassGeometry.BodyKind.Ellipse,out _),"gamepad glass rejects clipped or excessive canvas");
    Check(!GamepadGlassGeometry.TryCreate(120,120,1,120,120,double.NaN,1,GamepadGlassGeometry.BodyKind.DPad,out _)&&!GamepadGlassGeometry.TryCreate(120,120,1,120,120,12,1.1,GamepadGlassGeometry.BodyKind.DPad,out _),"gamepad glass rejects invalid radius or opacity");
    Check(PadGlassGeometry.TryCreate(-500,100,360,260,1,-1920,0,0,1080,out var padGlassGeometry)&&padGlassGeometry is {Inset:1,Right:359,Bottom:259,Radius:12,RegionDiameter:24},"Pad glass original DIP geometry on negative monitor");
    Check(PadGlassGeometry.TryCreate(100,100,540,390,1.5,0,0,1920,1080,out var scaledPadGlass)&&scaledPadGlass is {Inset:1.5f,Radius:18,RegionDiameter:36},"Pad glass scales corners with DPI");
    Check(!PadGlassGeometry.TryCreate(-100,100,360,260,1,-1920,0,0,1080,out _),"Pad glass refuses cross-monitor rectangle");
    Check(!PadGlassGeometry.TryCreate(0,0,2049,260,1,0,0,3840,2160,out _),"Pad glass refuses excessive canvas");
    Check(!PadGlassGeometry.TryCreate(0,0,4,4,2,0,0,1920,1080,out _)&&!PadGlassGeometry.TryCreate(0,0,360,260,double.NaN,0,0,1920,1080,out _),"Pad glass rejects degenerate or nonfinite geometry");
    Check(!PadGlassGeometry.TryCreate(int.MaxValue-10,0,100,100,1,0,0,int.MaxValue,1080,out _),"Pad glass bounds use widened arithmetic");
    ArkAcceptanceObserver.Test(Check);
    GamepadAcceptanceObserver.Test(Check);
    var touchSamples=new List<(uint Phase,int X,int Y)>();int touchAborts=0;
    var contacts=new PresentationTouchContacts((phase,x,y)=>touchSamples.Add((phase,x,y)),()=>touchAborts++);
    contacts.Down(0,0,0,true);contacts.Down(10,1,2,false);contacts.Move(10,2,3);
    Check(touchSamples.Count==0,"local presentation rejects zero/outside/orphan contact");
    Check(contacts.Idle,"glass reentry physical contact scope initially idle");
    contacts.Down(10,-100,40,true);contacts.Down(10,-100,40,true);
    Check(!contacts.Idle,"glass reentry detects physical contact even before native reply");
    contacts.Move(10,-80,50);contacts.Up(10,-60,60);
    Check(touchSamples.SequenceEqual(new (uint,int,int)[]{(1,-100,40),(2,-80,50),(3,-60,60)}),"local presentation single contact transitions and signed geometry");
    touchSamples.Clear();contacts.Down(11,-100,0,true);contacts.Down(12,0,20,false);
    contacts.Move(11,-80,40);contacts.Up(12,20,40);contacts.Move(11,-30,60);contacts.Up(11,-30,60);
    Check(touchSamples.SequenceEqual(new (uint,int,int)[]{(1,-100,0),(5,-50,10),(6,-40,30),(7,-30,40)}),"local presentation two contact midpoint and remaining contact suppression");
    touchSamples.Clear();contacts.Down(13,10,20,true);contacts.Down(14,30,40,true);contacts.Lost(13);contacts.Move(14,40,50);contacts.Up(14,40,50);
    Check(touchSamples.SequenceEqual(new (uint,int,int)[]{(1,10,20),(5,20,30),(4,0,0)}),"local presentation capture loss cancels once");
    touchSamples.Clear();contacts.Down(15,0,0,true);contacts.Down(16,20,20,true);contacts.Down(17,40,40,true);
    Check(touchAborts==1&&touchSamples.SequenceEqual(new (uint,int,int)[]{(1,0,0),(5,10,10),(4,0,0)}),"local presentation third contact fails closed");
    contacts.Reset();touchSamples.Clear();contacts.Down(18,0,0,true);contacts.CancelAll();contacts.Up(18,0,0);contacts.Down(19,20,30,true);contacts.Up(19,20,30);
    Check(touchSamples.SequenceEqual(new (uint,int,int)[]{(1,0,0),(4,0,0),(1,20,30),(3,20,30)}),"local presentation cancellation resets for fresh contact");

    var rawSamples=new List<PresentationRawContacts.Sample>();int rawAbort=0;
    PresentationRawContacts Raw()=>new(sample=>{rawSamples.Add(sample);return true;},()=>rawAbort++);
    var rawTouch=Raw();
    rawTouch.Down(0,0,0,true);rawTouch.Down(1,0,0,false);rawTouch.Move(1,0,0);
    Check(rawSamples.Count==0,"rawTouch touch rejects invalid, outside and orphan contact");
    for(uint i=1;i<=5;i++)rawTouch.Down(i,-100+(int)i*10,20,true);
    rawTouch.Move(2,-45,30);rawTouch.Move(4,100,50);rawTouch.Up(3,-70,20);rawTouch.Move(5,40,80);
    Check(rawSamples.Count==9&&rawSamples.Select(s=>s.Id).SequenceEqual(new uint[]{1,2,3,4,5,2,4,3,5})&&rawSamples.Select(s=>s.Sequence).SequenceEqual(Enumerable.Range(1,9).Select(i=>(uint)i)),"rawTouch touch preserves five independent IDs and interleaved movement");
    var wire=rawSamples[0].Encode();
    Check(wire.Length==20&&System.Buffers.Binary.BinaryPrimitives.ReadUInt32LittleEndian(wire.AsSpan(8,4))==1&&System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(wire.AsSpan(12,4))==-90,"rawTouch touch exact signed little-endian wire format");
    rawTouch.Lost(2);rawTouch.Move(4,0,0);rawTouch.Down(9,0,0,true);
    Check(rawAbort==1&&rawSamples.Count==10&&rawSamples[^1].Phase==4&&rawSamples[^1].Id==0,"rawTouch touch capture loss cancels scope without restarting");
    rawSamples.Clear();rawTouch=Raw();
    for(uint i=1;i<=9;i++)rawTouch.Down(i,0,0,true);
    Check(rawAbort==2&&rawSamples.Count==8,"rawTouch touch bounded simultaneous contacts");
    rawSamples.Clear();rawTouch=new(sample=>false,()=>rawAbort++);
    rawTouch.Down(1,0,0,true);rawTouch.Down(2,0,0,true);
    Check(rawAbort==3&&rawSamples.Count==0,"rawTouch touch transport rejection ends scope");
    rawTouch=Raw();rawTouch.Down(7,0,0,true);rawTouch.Reset();rawTouch.Down(8,0,0,true);
    Check(rawSamples.Count==1,"rawTouch touch scope cannot be reused after reset");

    var slottedSamples=new List<PresentationSlottedContacts.Sample>();int slottedAborts=0;
    PresentationSlottedContacts Slotted()=>new(4,s=>{slottedSamples.Add(s);return true;},()=>slottedAborts++);
    var slotted=Slotted();var slot0=slotted.Window(0);var slot1=slotted.Window(1);var slot2=slotted.Window(2);
    slot0.Down(11,-200,100,true);slot1.Down(12,500,200,true);slot2.Down(13,700,200,true);
    slot0.Move(11,-120,150);slot1.Up(12,500,200);slot2.Move(13,710,200);
    Check(slottedSamples.Select(s=>s.Slot).SequenceEqual(new[]{0,1,2,0,1,2})&&slottedSamples.Select(s=>s.Pointer.Sequence).SequenceEqual(Enumerable.Range(1,6).Select(i=>(uint)i)),"slotted gamepad interleaved IDs share a single sequence");
    var slotWire=slottedSamples[0].Encode();
    Check(slotWire.Length==28&&System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(slotWire.AsSpan(0,4))==0&&System.Buffers.Binary.BinaryPrimitives.ReadUInt32LittleEndian(slotWire.AsSpan(12,4))==11&&System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(slotWire.AsSpan(16,4))==-200&&System.Buffers.Binary.BinaryPrimitives.ReadUInt32LittleEndian(slotWire.AsSpan(24,4))==1,"slotted exact 28-byte wire and generation");
    slot1.CancelAll();Check(slottedSamples.Count==6&&slottedAborts==0,"idle unrelated window cancellation does not revoke other contacts");
    slot2.Lost(13);slot0.Move(11,0,0);
    Check(slottedAborts==1&&slottedSamples.Count==7&&slottedSamples[^1].Slot==-1&&slottedSamples[^1].Pointer.Phase==4,"slotted capture loss emits global cancellation once");
    slottedSamples.Clear();slotted=Slotted();slot0=slotted.Window(0);slot1=slotted.Window(1);
    slot0.Down(14,0,0,true);slot1.Move(14,10,10);slot0.Up(14,0,0);
    Check(slottedAborts==2&&slottedSamples.Count==1,"slotted wrong-window movement revokes session");
    var passiveSamples=new List<PresentationSlottedContacts.Sample>();
    var passive=new PresentationSlottedContacts(5,s=>{passiveSamples.Add(s);return true;},()=>{},7);
    var passiveShield=passive.Window(4);var passiveSelector=passive.Window(3);
    Check(passive.Idle,"gamepad local release gate initially idle");
    passiveShield.Down(101,50,400,true);passiveSelector.Down(102,330,40,true);passiveSelector.Up(102,330,40);
    Check(!passive.Idle&&passiveSamples.Select(s=>s.Slot).SequenceEqual(new[]{4,3,3}),"gamepad local release gate waits for passive shield");
    passiveShield.Up(101,50,400);Check(passive.Idle&&passiveSamples[^1].Generation==7&&passiveSamples[^1].Pointer.Sequence==4,"gamepad shield lift shares sequence and generation");
    passive.Reset();Check(!passive.Idle,"gamepad stopped transport cannot authorize release");
    slottedSamples.Clear();slotted=Slotted();slot0=slotted.Window(0);slot1=slotted.Window(1);
    slot0.Down(15,0,0,true);slot1.Down(15,0,0,true);
    Check(slottedAborts==3&&slottedSamples.Count==1,"slotted duplicate physical ID in another window rejected");
    slottedSamples.Clear();slotted=Slotted();slot0=slotted.Window(0);slot1=slotted.Window(1);
    for(uint i=1;i<=4;i++){slot0.Down(i,0,0,true);slot1.Down(i+4,0,0,true);}
    slot1.Down(9,0,0,true);
    Check(slottedAborts==4&&slottedSamples.Count==8,"slotted capacity is global across windows");
    slottedSamples.Clear();slotted=Slotted();slot0=slotted.Window(0);slot1=slotted.Window(1);slot0.Down(1,0,0,true);slot0.Reset();slot1.Down(2,0,0,true);
    Check(slottedSamples.Count==1,"slotted teardown cannot restart another window");
    var auxConfig=new TouchAssistant.Models.GamepadSettings{ShowLayoutSelector=true};
    var auxLayout=new TouchAssistant.Models.GamepadLayout{
        Controls=new(){new(),new(),new()},Shields=new(){new(),new(){Enabled=true},new()}
    };
    auxConfig.Layouts.Add(auxLayout);
    auxConfig.Layouts.Add(new(){Target="example.exe",Controls=new(){new()}});
    var auxBefore=System.Text.Json.JsonSerializer.Serialize(auxConfig);
    var auxPlan=GamepadPresentationLayout.Build(auxConfig,0);
    Check(auxPlan!=null&&auxPlan.Length==5&&auxPlan[3]==new GamepadPresentationLayout.Node(GamepadPresentationNodeRole.Selector,0,3)&&auxPlan[4]==new GamepadPresentationLayout.Node(GamepadPresentationNodeRole.Shield,1,5),"gamepad managed auxiliary slots match native fixture");
    Check(auxPlan!=null&&GamepadPresentationLayout.Matches(auxConfig,0,auxPlan)&&!GamepadPresentationLayout.Matches(auxConfig,0,auxPlan.Reverse().ToArray()),"gamepad managed rejects reordered node mapping");
    Check(GamepadPresentationLayout.Build(auxConfig,1)==null&&GamepadPresentationLayout.Build(auxConfig,2)==null,"gamepad managed rejects bound or missing layout");
    Check(System.Text.Json.JsonSerializer.Serialize(auxConfig)==auxBefore,"gamepad mapping leaves settings untouched");
    auxLayout.Controls=Enumerable.Range(0,128).Select(_=>new TouchAssistant.Models.GamepadControl()).ToList();
    Check(GamepadPresentationLayout.Build(auxConfig,0)==null,"gamepad managed auxiliary capacity includes selector and shield");
    var legacyAux=new TouchAssistant.Models.GamepadSettings{Layouts=new(){new(){Controls=new(){new()},Shield=new(){Enabled=true},Shields=null}}};
    Check(GamepadPresentationLayout.Build(legacyAux,0)?.Length==2&&legacyAux.Layouts[0].Shields==null,"gamepad legacy shield mapping does not normalize settings");
    var workRect=new GamepadPresentationLayout.Rect(-1000,0,1000,800);
    var shieldRects=new[]{new GamepadPresentationLayout.Rect(-1000,0,500,800)};
    var safeController=GamepadPresentationLayout.ControllerRect(workRect,400,200,shieldRects);
    Check(safeController.HasValue&&!safeController.Value.Intersects(shieldRects[0]),"gamepad controller avoids shield on negative monitor");
    Check(GamepadPresentationLayout.ControllerRect(workRect,400,200,new[]{workRect})==null,"gamepad full-screen shield refuses controller placement");
    Check(GamepadPresentationLayout.ControllerRect(workRect,1200,200,Array.Empty<GamepadPresentationLayout.Rect>())==null,"gamepad oversized controller placement rejected");
    var nav=new CenterNavigationTransition();
    Check(nav.BeginClose()&&nav.Request(CenterDestination.Settings,"Dial")&&nav.Complete(true)==CenterDestination.Settings&&nav.Feature=="Dial","tray navigation accepted during dismissal");
    Check(!nav.Request(CenterDestination.Center)&&!nav.BeginClose(),"sealed center rejects late navigation");
    nav=new CenterNavigationTransition();
    Check(nav.Request(CenterDestination.Settings)&&nav.BeginClose()&&nav.Request(CenterDestination.Center)&&nav.Complete(true)==CenterDestination.Center,"latest tray destination wins");
    nav=new CenterNavigationTransition();
    Check(nav.Request(CenterDestination.Settings)&&nav.BeginClose()&&nav.Complete(false)==CenterDestination.Exit,"navigation refuses uncertain resource release");
    nav=new CenterNavigationTransition();
    Check(nav.BeginClose()&&nav.Complete(true)==CenterDestination.Exit,"ordinary dismissal exits");
    nav=new CenterNavigationTransition();
    Check(nav.RequestDial(true)&&nav.BeginClose()&&!nav.RequestDial(false)&&nav.Complete(true)==CenterDestination.Dial&&nav.DialVisible==true,"dial explicit show survives dismissal and duplicate clicks");
    Check(!nav.RequestDial(false)&&!nav.Request(CenterDestination.Center),"sealed dial handoff rejects late requests");
    nav=new CenterNavigationTransition();
    Check(nav.RequestDial(false)&&nav.BeginClose()&&nav.Complete(true)==CenterDestination.Dial&&nav.DialVisible==false,"dial explicit hide survives dismissal");
    nav=new CenterNavigationTransition();
    Check(nav.RequestDial(true)&&nav.BeginClose()&&nav.Complete(false)==CenterDestination.Exit&&nav.DialVisible==null,"dial handoff denied on uncertain release");
    nav=new CenterNavigationTransition();
    Check(nav.RequestDial(true)&&nav.BeginClose()&&nav.Request(CenterDestination.Settings,"Dial")&&nav.Complete(true)==CenterDestination.Settings&&nav.DialVisible==null,"tray navigation supersedes unsealed dial intent");
    nav=new CenterNavigationTransition();
    Check(nav.BeginClose()&&!nav.RequestDial(true)&&!nav.Request(CenterDestination.Dial)&&nav.Complete(true)==CenterDestination.Exit,"already closing center rejects fresh dial intent");
    var never=new CenterSubscriptionLifetime();
    Check(await never.ReleaseAsync(_=>throw new Exception("unexpected release"),TimeSpan.FromSeconds(1)),"center early close without admission");
    Check(await never.Begin(()=>throw new Exception("unexpected admission"))==Guid.Empty,"center closed rejects late admission");
    var pending=new CenterSubscriptionLifetime();
    var handshake=new TaskCompletionSource<Guid>(TaskCreationOptions.RunContinuationsAsynchronously);
    var firstAdmission=pending.Begin(()=>handshake.Task);
    Check(ReferenceEquals(firstAdmission,pending.Begin(()=>throw new Exception("duplicate admission"))),"center handshake single flight");
    var expected=Guid.NewGuid();Guid released=Guid.Empty;
    var close=pending.ReleaseAsync(token=>{released=token;return Task.FromResult(true);},TimeSpan.FromSeconds(1));
    Check(!close.IsCompleted,"center close waits for pending handshake");
    handshake.SetResult(expected);
    Check(await close&&released==expected,"center pending handshake released by exact token");
    var ambiguous=new CenterSubscriptionLifetime();
    _=ambiguous.Begin(()=>Task.FromException<Guid>(new IOException("lost reply")));
    Check(!await ambiguous.ReleaseAsync(_=>Task.FromResult(true),TimeSpan.FromSeconds(1)),"center ambiguous handshake fails closed");
    var denied=new CenterSubscriptionLifetime();
    _=denied.Begin(()=>Task.FromResult(expected));
    Check(!await denied.ReleaseAsync(_=>Task.FromResult(false),TimeSpan.FromSeconds(1)),"center unconfirmed release fails closed");
    var path=Path.Combine(folder.FullName,"settings.json");
    var fixture=File.ReadAllText(args[1]);
    File.WriteAllText(path,fixture,new UTF8Encoding(true));
    var start=new ProcessStartInfo(args[0]){UseShellExecute=false,RedirectStandardInput=true,RedirectStandardOutput=true,CreateNoWindow=true};
    start.ArgumentList.Add("--managed-ipc");start.ArgumentList.Add(folder.FullName);start.ArgumentList.Add(suffix);
    server=Process.Start(start)??throw new Exception("Native test process failed");
    Check(await server.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(10))=="READY","native test endpoint");
    var client=new NativeSettingsClient(suffix);
    var first=client.Read();
    async Task<bool> EditRefused(Func<Task> action){
        try{await action();return false;}catch(IOException){return true;}
    }
    var tabletBefore=File.ReadAllBytes(path);
    Check(await EditRefused(()=>client.SetTabletVolumeModeAsync(Guid.NewGuid(),0)),"tablet mode stale revision refused");
    foreach(byte modeValue in new byte[]{0,1,2})
        Check(await EditRefused(()=>client.SetTabletVolumeModeAsync(first.Revision,modeValue)),"tablet mode absent verified owner refused "+modeValue);
    bool invalidMode=false;try{await client.SetTabletVolumeModeAsync(first.Revision,3);}catch(ArgumentException){invalidMode=true;}
    Check(invalidMode,"tablet mode unknown choice refused by client");
    Check(File.ReadAllBytes(path).SequenceEqual(tabletBefore)&&client.Read().Revision==first.Revision,"tablet mode denied writes preserve disk and revision");
    Check(await EditRefused(async()=>{await client.BeginTabletVerificationAsync(Guid.NewGuid());}),"tablet verification stale begin refused");
    var verificationToken=await client.BeginTabletVerificationAsync(first.Revision);
    using(var verificationSignal=System.Threading.EventWaitHandle.OpenExisting(NativeSettingsClient.TabletScanEventName(verificationToken))){
        Check(verificationSignal.WaitOne(1000),"tablet verification progress event");
        Check(await EditRefused(async()=>{await client.BeginTabletVerificationAsync(first.Revision);}),"tablet verification duplicate refused");
        Check(await EditRefused(async()=>{await client.ReadTabletVerificationAsync(Guid.NewGuid());}),"tablet verification wrong token refused");
        Check(await EditRefused(async()=>{await client.ReadTabletScanAsync(verificationToken);}),"tablet verification cannot read scan payload");
        Check(await EditRefused(()=>client.CommitTabletSelectionAsync(verificationToken,0,0)),"tablet verification cannot select device");
        var verificationProgress=await client.ReadTabletVerificationAsync(verificationToken);
        Check(verificationProgress.Step==3&&!verificationProgress.Terminal&&!verificationProgress.Passed,"tablet verification progress typed");
        Check(verificationSignal.WaitOne(1000),"tablet verification terminal event");
        var verified=await client.ReadTabletVerificationAsync(verificationToken);
        Check(verified.Passed&&verified.Terminal&&verified.Cleanup==1&&verified.Reports==42,"tablet verification terminal confirmed release");
        await client.EndTabletVerificationAsync(verificationToken);
        Check(verificationSignal.WaitOne(1000),"tablet verification end signals waiter");
        Check(await EditRefused(async()=>{await client.ReadTabletVerificationAsync(verificationToken);}),"tablet verification ended token refused");
    }
    var verifiedFlow=await client.VerifyTabletAsync(first.Revision,new Progress<NativeSettingsClient.TabletVerificationSnapshot>(_=>{}),System.Threading.CancellationToken.None);
    Check(verifiedFlow.Passed,"tablet verification full event flow");
    Check(File.ReadAllBytes(path).SequenceEqual(tabletBefore)&&client.Read().Revision==first.Revision,"tablet verification read-only unchanged disk");
    var premature=new byte[13];premature[0]=1;premature[1]=2;premature[3]=14;premature[8]=1;
    bool prematureDenied=false;try{NativeSettingsClient.DecodeTabletVerification(Guid.Empty,premature);}catch(IOException){prematureDenied=true;}
    Check(prematureDenied,"tablet verification premature pass denied");
    premature[3]=15;premature[8]=0;
    Check(!NativeSettingsClient.DecodeTabletVerification(Guid.Empty,premature).Passed,"tablet verification pass requires release");
    premature[8]=2;
    Check(!NativeSettingsClient.DecodeTabletVerification(Guid.Empty,premature).Passed,"tablet verification uncertain release never passes");
    Check(await EditRefused(async()=>{await client.BeginTabletScanAsync(Guid.NewGuid());}),"tablet scan stale revision refused");
    var scanToken=await client.BeginTabletScanAsync(first.Revision);
    using(var scanSignal=System.Threading.EventWaitHandle.OpenExisting(NativeSettingsClient.TabletScanEventName(scanToken))){
        Check(scanSignal.WaitOne(1000),"tablet scan completion event");
        Check(await EditRefused(async()=>{await client.BeginTabletScanAsync(first.Revision);}),"tablet scan duplicate refused");
        Check(await EditRefused(async()=>{await client.ReadTabletScanAsync(Guid.NewGuid());}),"tablet scan wrong read token refused");
        Check(await EditRefused(()=>client.EndTabletScanAsync(Guid.NewGuid())),"tablet scan wrong end token refused");
        var scan=await client.ReadTabletScanAsync(scanToken);
        Check(scan.State==2&&scan.Readers.Length==1&&scan.Readers[0].Path=="fixture-reader"&&scan.Readers[0].Volumes.SequenceEqual(new[]{"fixture-volume"}),"tablet scan typed candidate transport");
        await client.EndTabletScanAsync(scanToken);
        Check(scanSignal.WaitOne(1000),"tablet scan end wakes waiter");
        Check(await EditRefused(async()=>{await client.ReadTabletScanAsync(scanToken);}),"tablet scan ended token refused");
    }
    var retainedScan=await client.ScanTabletSelectionAsync(first.Revision,System.Threading.CancellationToken.None);
    Check(retainedScan.Token!=Guid.Empty&&(await client.ReadTabletScanAsync(retainedScan.Token)).Readers.Length==1,"tablet selection retains exact scan scope");
    Check(await EditRefused(()=>client.CommitTabletSelectionAsync(Guid.NewGuid(),0,0)),"tablet selection wrong token refused");
    Check(await EditRefused(()=>client.CommitTabletSelectionAsync(retainedScan.Token,1,0)),"tablet selection unscanned reader refused");
    Check(await EditRefused(()=>client.CommitTabletSelectionAsync(retainedScan.Token,0,1)),"tablet selection unmatched volume refused");
    Check(await EditRefused(()=>client.CommitTabletSelectionAsync(retainedScan.Token,0,0)),"tablet selection worker refuses absent verified owner");
    Check(await EditRefused(()=>client.CommitTabletSelectionAsync(retainedScan.Token,0,0)),"tablet selection consumed scope cannot replay");
    await client.EndTabletScanAsync(retainedScan.Token);
    Check(File.ReadAllBytes(path).SequenceEqual(tabletBefore)&&client.Read().Revision==first.Revision,"rejected tablet selections preserve disk and revision");
    var scanCandidates=await client.ScanTabletCandidatesAsync(first.Revision,System.Threading.CancellationToken.None);
    Check(scanCandidates.Length==1&&scanCandidates[0].Name=="Fixture reader","tablet scan full event wait and scope release");
    Check(File.ReadAllBytes(path).SequenceEqual(tabletBefore)&&client.Read().Revision==first.Revision,"tablet scan read-only unchanged disk and revision");
    foreach(string invalidScan in new[]{"{}","[{}]","[{\"Path\":\"\",\"Name\":\"reader\",\"Volumes\":[]}]","[{\"Path\":\"p\",\"Name\":\"r\",\"Volumes\":[\"v\",\"V\"]}]"}){
        bool scanDenied=false;try{NativeSettingsClient.DecodeTabletScan(Guid.Empty,new byte[]{2}.Concat(System.Text.Encoding.UTF8.GetBytes(invalidScan)).ToArray());}catch(IOException){scanDenied=true;}
        Check(scanDenied,"tablet scan malformed candidates refused");
    }
    var tabletStatus=await client.QueryTabletRuntimeAsync();
    Check(tabletStatus.Reader==NativeSettingsClient.TabletReaderRuntime.Error&&tabletStatus.Lease==NativeSettingsClient.TabletLeaseRuntime.RestoreUnknown&&
        tabletStatus.Error==5&&tabletStatus.AudioFailed&&tabletStatus.ReloadBlocked&&!tabletStatus.RelayRunning,"tablet native status typed transport");
    Check(File.ReadAllBytes(path).SequenceEqual(tabletBefore)&&client.Read().Revision==first.Revision,"tablet status is read-only");
    foreach(var invalid in new[]{new byte[]{1,4,7,0x15,0,0,0,0},new byte[]{1,0,0,1,0,0,0,0},new byte[]{1,1,8,1,0,0,0,0},new byte[]{1,1,0,0x81,0,0,0,0},new byte[]{1}}){
        bool tabletDenied=false;try{NativeSettingsClient.DecodeTabletRuntime(Guid.Empty,invalid);}catch(IOException){tabletDenied=true;}
        Check(tabletDenied,"tablet malformed runtime status refused");
    }
    var recordingBefore=File.ReadAllBytes(path);
    foreach(byte kind in new byte[]{1,2}){
        var captureToken=await client.BeginPhysicalRecordingAsync(kind);
        using var signal=System.Threading.EventWaitHandle.OpenExisting(NativeSettingsClient.RecordingEventName(captureToken));
        Check(signal.WaitOne(1000),"recording named event transport "+kind);
        Check(await EditRefused(async()=>{await client.BeginPhysicalRecordingAsync(kind);}),"recording duplicate begin denied "+kind);
        Check(await EditRefused(async()=>{await client.TakePhysicalRecordingAsync(Guid.NewGuid(),kind);}),"recording foreign token refused "+kind);
        Check(await EditRefused(()=>client.EndPhysicalRecordingAsync(Guid.NewGuid())),"recording foreign end refused "+kind);
        var recorded=await client.TakePhysicalRecordingAsync(captureToken,kind);
        Check(recorded.SequenceEqual(kind==1?new uint[]{65,0x202}:new uint[]{0x1000,0x11000}),"recording typed values "+kind);
        Check((await client.TakePhysicalRecordingAsync(captureToken,kind)).Length==0,"recording drain once "+kind);
        await client.EndPhysicalRecordingAsync(captureToken);
        Check(signal.WaitOne(1000),"recording end wakes waiter "+kind);
        Check(await EditRefused(async()=>{await client.TakePhysicalRecordingAsync(captureToken,kind);}),"recording ended token refused "+kind);
    }
    Check(File.ReadAllBytes(path).SequenceEqual(recordingBefore)&&client.Read().Revision==first.Revision,"recording transport never writes settings");
    foreach(var bad in new[]{new byte[]{1,0,0,0,0},new byte[]{2,0,0,0,128},new byte[]{1,65},new byte[]{3}}){
        bool refused=false;try{NativeSettingsClient.DecodePhysicalRecording(Guid.Empty,bad,bad[0]);}catch(IOException){refused=true;}
        Check(refused,"recording malformed response refused");
    }
    Check(await EditRefused(async()=>{await client.BeginGamepadEditAsync(Guid.NewGuid(),0);}),"gamepad edit stale begin refused");
    Check(await EditRefused(async()=>{await client.BeginGamepadEditAsync(first.Revision,1);}),"gamepad edit non-global layout refused by fixture");
    var editBefore=File.ReadAllBytes(path);
    var editToken=await client.BeginGamepadEditAsync(first.Revision,0);
    Check(editToken!=Guid.Empty,"gamepad edit typed begin grant");
    Check(await EditRefused(async()=>{await client.BeginGamepadEditAsync(first.Revision,0);}),"gamepad edit duplicate begin refused");
    Check(await EditRefused(()=>client.CommitGamepadEditAsync(Guid.NewGuid())),"gamepad edit wrong save token refused");
    Check(await EditRefused(()=>client.CancelGamepadEditAsync(Guid.NewGuid())),"gamepad edit wrong cancel token refused");
    Check(File.ReadAllBytes(path).SequenceEqual(editBefore),"gamepad edit staging does not write disk");
    await client.CancelGamepadEditAsync(editToken);
    Check(File.ReadAllBytes(path).SequenceEqual(editBefore)&&client.Read().Revision==first.Revision,"gamepad edit cancel leaves file and revision unchanged");
    Check(await EditRefused(()=>client.CommitGamepadEditAsync(editToken)),"gamepad edit cancelled token cannot replay");
    editToken=await client.BeginGamepadEditAsync(first.Revision,0);
    await client.CancelGamepadEditAsync(Guid.Empty);
    Check(await EditRefused(()=>client.CommitGamepadEditAsync(editToken)),"gamepad edit exact owner tokenless cancel");
    editToken=await client.BeginGamepadEditAsync(first.Revision,0);
    var conflictDocument=(JsonObject)first.Document.DeepClone();conflictDocument["GamepadEditConflict"]=true;
    client.Write(first.Revision,conflictDocument);
    var conflict=client.Read();
    var conflictBytes=File.ReadAllBytes(path);
    Check(await EditRefused(()=>client.CommitGamepadEditAsync(editToken)),"gamepad edit stale commit refused by worker");
    Check(File.ReadAllBytes(path).SequenceEqual(conflictBytes)&&client.Read().Revision==conflict.Revision,"gamepad edit stale commit preserves newer file");
    editToken=await client.BeginGamepadEditAsync(conflict.Revision,0);
    await client.CommitGamepadEditAsync(editToken);
    var editSaved=client.Read();
    var control=editSaved.Document["Gamepad"]!["Layouts"]![0]!["Controls"]![0]!;
    Check(editSaved.Revision!=conflict.Revision&&control["X"]!.GetValue<int>()==321&&control["Y"]!.GetValue<int>()==432,
        "gamepad edit durable geometry readback");
    Check(JsonNode.DeepEquals(JsonNode.Parse(File.ReadAllText(path)),editSaved.Document),"gamepad edit pipe readback equals disk");
    Check(editSaved.Document["GamepadEditConflict"]!.GetValue<bool>()&&JsonNode.DeepEquals(editSaved.Document["Gamepad"]!["Enabled"],conflict.Document["Gamepad"]!["Enabled"]),
        "gamepad edit preserves unrelated config and enabled state");
    Check(await EditRefused(()=>client.CommitGamepadEditAsync(editToken)),"gamepad edit committed token cannot replay");
    // Restore fixture before unrelated assertions, using the regular writer.
    client.Write(editSaved.Revision,first.Document);
    first=client.Read();
    Check(await client.OverlayStateAsync()==0x5f,"runtime overlay capability and enabled mask");
    Check(await client.QueryBallPresentationAsync()==new NativeSettingsClient.BallPresentationSnapshot(-800,345,true,true,false,false),"ball presentation signed coordinates and state");
    Check(await client.QueryDialPresentationAsync()==new NativeSettingsClient.DialPresentationSnapshot(-600,420,true,true,true,2),"dial presentation signed coordinates and selected tool");
    var dialGrant=await client.AcquireDialPresentationAsync(_=>{});
    Check(await client.ReserveBallGlassAsync(dialGrant.Token,_=>{}) is { BlurLod:3 },"Dial authoritative glass reservation transport");
    Check(await client.ObserveBallGlassAsync(_=>{},dial:true)==new NativeSettingsClient.BallGlassObservation(11,true,true),"Dial read-only glass observation transport");
    Check(dialGrant.Token!=Guid.Empty&&dialGrant.X==-600&&dialGrant.Y==420&&dialGrant.Tool==2,"dial grant exact token and position");
    Check(await client.QueryDialPresentationAsync()==new NativeSettingsClient.DialPresentationSnapshot(-600,420,true,false,false,2,true),"dial query proves native lease and hidden state");
    Check((await client.ReadDialVisualAsync(dialGrant.Token)).Tool==2,"dial visual read token and tool");
    Check((await client.DialPointerAsync(dialGrant.Token,1,1,-600,420)).Inner,"dial inner pointer IPC");
    var dialDragged=await client.DialPointerAsync(dialGrant.Token,2,2,-550,420);
    Check(dialDragged.Moving&&dialDragged.X==-550,"dial native drag IPC");
    Check(!(await client.DialPointerAsync(dialGrant.Token,4,3,0,0)).Pressed,"dial cancel IPC");
    bool staleDial=false;try{await client.DialPointerAsync(dialGrant.Token,1,2,-550,420);}catch(IOException){staleDial=true;}
    Check(staleDial,"dial replay rejected");
    bool wrongDial=false;try{await client.ReadDialVisualAsync(Guid.NewGuid());}catch(IOException){wrongDial=true;}
    Check(wrongDial,"dial foreign token rejected");
    var padInitial=await client.QueryPadPresentationAsync();
    Check(padInitial.Enabled&&padInitial.Visible&&!padInitial.Leased&&padInitial.Geometry.X==-500,"pad query initial native geometry");
    var padGrant=await client.AcquirePadPresentationAsync(_=>{});
    Check(await client.ReserveBallGlassAsync(padGrant.Token,_=>{}) is { BlurLod:3 },"Pad authoritative glass reservation transport");
    Check(await client.ObserveBallGlassAsync(_=>{},pad:true)==new NativeSettingsClient.BallGlassObservation(13,true,true),"Pad read-only glass observation transport");
    Check(padGrant.Token!=Guid.Empty&&padGrant.Geometry==padInitial.Geometry,"pad typed grant and geometry");
    var padHidden=await client.QueryPadPresentationAsync();
    Check(padHidden.Enabled&&!padHidden.Visible&&padHidden.Leased,"pad typed query proves lease");
    Check((await client.ReadPadVisualAsync(padGrant.Token)).Contacts==0,"pad initial visual read");
    bool padCross=false;try{await client.ReadPadVisualAsync(dialGrant.Token);}catch(IOException){padCross=true;}
    Check(padCross,"pad rejects cross component token");
    var leftPad=await client.PadPointerAsync(padGrant.Token,new(1,1,1,-400,340));
    var bothPad=await client.PadPointerAsync(padGrant.Token,new(1,2,2,-220,340));
    Check(leftPad.Left&&!leftPad.Right&&bothPad.Left&&bothPad.Right&&bothPad.Contacts==2,"pad independent button IPC");
    var rightPad=await client.PadPointerBatchAsync(padGrant.Token,new PresentationRawContacts.Sample[]{new(2,3,2,-220,340),new(3,4,1,-400,340)});
    Check(!rightPad.Left&&rightPad.Right&&rightPad.Contacts==1,"pad independent release IPC");
    bool padReplay=false;try{await client.PadPointerAsync(padGrant.Token,new(2,4,2,-220,340));}catch(IOException){padReplay=true;}
    bool padRevoked=false;try{await client.ReadPadVisualAsync(padGrant.Token);}catch(IOException){padRevoked=true;}
    Check(padReplay&&padRevoked,"pad replay revokes visual model");
    var arkInitial=await client.QueryArkPresentationAsync();
    Check(arkInitial.Enabled&&arkInitial.Visible&&!arkInitial.Leased&&arkInitial.Header.Count==6,"ark query initial geometry and count");
    var arkGrant=await client.AcquireArkPresentationAsync(_=>{});
    Check(await client.ReserveBallGlassAsync(arkGrant.Token,_=>{}) is { BlurLod:3 },"Ark authoritative glass reservation transport");
    Check(await client.ObserveBallGlassAsync(_=>{},ark:true)==new NativeSettingsClient.BallGlassObservation(12,true,true),"Ark read-only glass observation transport");
    Check(arkGrant.Token!=Guid.Empty&&arkGrant.Header==arkInitial.Header,"ark grant exact geometry and count");
    var arkHidden=await client.QueryArkPresentationAsync();
    Check(arkHidden.Enabled&&!arkHidden.Visible&&arkHidden.Leased,"ark hidden lease query");
    var arkIdle=await client.ReadArkVisualAsync(arkGrant.Token);
    Check(!arkIdle.Expanded&&arkIdle.Bubbles.All(b=>!b.Visible)&&arkIdle.Pressed==-2,"ark collapsed visual state");
    bool arkCross=false;try{await client.ReadArkVisualAsync(padGrant.Token);}catch(IOException){arkCross=true;}
    Check(arkCross,"ark rejects foreign component token");
    Check(!await client.QueueCenterDialAsync(true,_=>{})&&!await client.QueueCenterDialAsync(false,_=>{}),"center Dial untracked show/hide rejected");
    Check(await client.QueryCenterDialHandoffAsync(_=>{})==6,"center Dial typed diagnostic status");
    var arkPressed=await client.ArkPointerAsync(arkGrant.Token,-1,1,1,-475,125);
    var arkExpanded=await client.ArkPointerAsync(arkGrant.Token,-1,3,2,-475,125);
    Check(arkPressed.Pressed==-1&&arkExpanded.Expanded&&arkExpanded.Bubbles.All(b=>b.Visible),"ark main tap expands native slots");
    var arkBubble=await client.ArkPointerAsync(arkGrant.Token,0,1,3,-640,50);
    Check(arkBubble.Pressed==0,"ark bubble precise slot press");
    bool arkWrongSlot=false;try{await client.ArkPointerAsync(arkGrant.Token,1,2,4,-630,50);}catch(IOException){arkWrongSlot=true;}
    bool arkRevoked=false;try{await client.ReadArkVisualAsync(arkGrant.Token);}catch(IOException){arkRevoked=true;}
    Check(arkWrongSlot&&arkRevoked,"ark foreign slot revokes lease model");
    var nodeInitial=await client.QueryGamepadNodesAsync();
    Check(nodeInitial.Visible&&!nodeInitial.Leased&&nodeInitial.Nodes.Length==5&&nodeInitial.Nodes[0].Width==180&&nodeInitial.Nodes[2].Key.NativeIndex==2&&nodeInitial.Nodes[3].Key.Role==GamepadPresentationNodeRole.Selector&&nodeInitial.Nodes[4].Key==new GamepadPresentationLayout.Node(GamepadPresentationNodeRole.Shield,1,5),"gamepad typed native node inventory");
    var gamepadInitial=await client.QueryGamepadPresentationAsync();
    Check(gamepadInitial.Enabled&&gamepadInitial.Visible&&!gamepadInitial.Leased&&gamepadInitial.Header==new NativeSettingsClient.GamepadHeader(0,3),"gamepad exact initial layout identity");
    var gamepadGrant=await client.AcquireGamepadPresentationAsync(_=>{});
    Check(gamepadGrant.Token!=Guid.Empty&&gamepadGrant.Header==gamepadInitial.Header,"gamepad typed grant");
    var gamepadHidden=await client.QueryGamepadPresentationAsync();
    Check(gamepadHidden.Leased&&!gamepadHidden.Visible,"gamepad native hidden grant state");
    var nodeLeased=await client.QueryGamepadNodesAsync();
    Check(nodeLeased.Leased&&!nodeLeased.Visible&&nodeLeased.Header.Layout==gamepadGrant.Header.Layout&&nodeLeased.Nodes.Count(n=>n.Key.Role==GamepadPresentationNodeRole.Control)==gamepadGrant.Header.Count&&nodeLeased.Nodes.SequenceEqual(nodeInitial.Nodes),"gamepad hidden inventory matches pre-grant nodes");
    var gamepadIdle=await client.ReadGamepadVisualAsync(gamepadGrant.Token);
    Check(await client.ReserveBallGlassAsync(gamepadGrant.Token,_=>{})==null,"gamepad glass reserve before registration refused");
    await client.RegisterGamepadWindowsAsync(gamepadGrant.Token,1,_=>{});
    Check(await client.ReserveBallGlassAsync(gamepadGrant.Token,_=>{}) is {BlurLod:3},"gamepad glass first registered generation transport");
    Check(await client.ObserveBallGlassAsync(_=>{},gamepad:true)==new NativeSettingsClient.BallGlassObservation(14,true,true),"gamepad read-only glass observation transport");
    bool regWrong=false;try{await client.RegisterGamepadWindowsAsync(arkGrant.Token,1,_=>{});}catch(IOException){regWrong=true;}
    Check(regWrong,"gamepad window registration rejects foreign token");
    bool regGeneration=false;try{await client.RegisterGamepadWindowsAsync(gamepadGrant.Token,2,_=>{});}catch(IOException){regGeneration=true;}
    Check(regGeneration,"gamepad window registration rejects wrong generation");
    var switchState=await client.QueryGamepadTransitionAsync(gamepadGrant.Token,_=>{});
    Check(switchState.Generation==1&&!switchState.SelectorPressed&&switchState.Release==null,"gamepad typed transition idle generation");
    bool releaseWithoutTicket=false;try{await client.AcknowledgeGamepadReleaseAsync(gamepadGrant.Token,new(1,2,3000),_=>{});}catch(IOException){releaseWithoutTicket=true;}
    Check(releaseWithoutTicket,"gamepad release without pending ticket rejected");
    Check(gamepadIdle.Controls.Length==3&&gamepadIdle.Controls.All(c=>!c.Pressed)&&gamepadIdle.Controls[0].Width==180,"gamepad initial full geometry");
    bool gamepadCross=false;try{await client.ReadGamepadVisualAsync(arkGrant.Token);}catch(IOException){gamepadCross=true;}
    Check(gamepadCross,"gamepad rejects foreign component token");
    var gamepadBoth=await client.GamepadPointerBatchAsync(gamepadGrant.Token,new PresentationSlottedContacts.Sample[]{
        new(0,new(1,1,11,190,130)),new(1,new(1,2,12,535,136)),new(2,new(1,3,13,685,136))});
    bool gamepadGap=false;
    try{await client.GamepadPointerBatchAsync(gamepadGrant.Token,new PresentationSlottedContacts.Sample[]{new(0,new(2,4,11,190,130)),new(1,new(2,6,12,535,136))});}catch(ArgumentException){gamepadGap=true;}
    Check(gamepadGap,"gamepad managed batch gap rejected before IPC");
    bool mixedGeneration=false;try{await client.GamepadPointerBatchAsync(gamepadGrant.Token,new PresentationSlottedContacts.Sample[]{new(0,new(2,4,11,190,130),1),new(1,new(2,5,12,535,136),2)});}catch(ArgumentException){mixedGeneration=true;}
    Check(mixedGeneration,"gamepad managed rejects mixed layout generations");
    Check(gamepadBoth.Controls.All(c=>c.Pressed),"gamepad three independent controls via IPC");
    var gamepadMove=await client.GamepadPointerAsync(gamepadGrant.Token,new(0,new(2,4,11,260,190)));
    Check(gamepadMove.Controls[0].Direction==2&&gamepadMove.Controls[0].Dx>49&&gamepadMove.Controls[1].Pressed,"gamepad native stick and button visual");
    var gamepadRelease=await client.GamepadPointerAsync(gamepadGrant.Token,new(1,new(3,5,12,535,136)));
    Check(!gamepadRelease.Controls[1].Pressed&&gamepadRelease.Controls[0].Pressed&&gamepadRelease.Controls[2].Pressed,"gamepad independent release");
    var shieldDown=await client.GamepadPointerAsync(gamepadGrant.Token,new(4,new(1,6,16,50,400)));
    Check(shieldDown.Controls.SequenceEqual(gamepadRelease.Controls),"gamepad IPC shield contact does not alter control visuals");
    await client.GamepadPointerAsync(gamepadGrant.Token,new(3,new(1,7,14,330,40)));
    Check((await client.QueryGamepadTransitionAsync(gamepadGrant.Token,_=>{})).SelectorPressed,"gamepad selector press feedback via IPC");
    await client.GamepadPointerAsync(gamepadGrant.Token,new(3,new(3,8,14,330,40)));
    Check((await client.QueryGamepadTransitionAsync(gamepadGrant.Token,_=>{})).Release==null,"gamepad IPC selector waits for held controls");
    await client.GamepadPointerBatchAsync(gamepadGrant.Token,new PresentationSlottedContacts.Sample[]{new(0,new(3,9,11,260,190)),new(2,new(3,10,13,685,136))});
    Check((await client.QueryGamepadTransitionAsync(gamepadGrant.Token,_=>{})).Release==null,"gamepad IPC waits after controls lift while shield held");
    await client.GamepadPointerAsync(gamepadGrant.Token,new(4,new(3,11,16,50,400)));
    var pendingSwitch=await client.QueryGamepadTransitionAsync(gamepadGrant.Token,_=>{});
    Check(pendingSwitch.Release is {Generation:1,Next:1},"gamepad IPC release ticket after all contacts lift");
    var newInventory=await client.AcknowledgeGamepadReleaseAsync(gamepadGrant.Token,pendingSwitch.Release!,_=>{});
    Check(newInventory.Header.Layout==1&&newInventory.Nodes.Length==2&&newInventory.Nodes[1].Key.Role==GamepadPresentationNodeRole.Selector,"gamepad IPC acknowledged next node inventory");
    var newState=await client.ReadGamepadVisualAsync(gamepadGrant.Token);
    Check(newState.Header==new NativeSettingsClient.GamepadHeader(1,1)&&!newState.Controls[0].Pressed&&(await client.QueryGamepadTransitionAsync(gamepadGrant.Token,_=>{})).Generation==2,"gamepad IPC fresh generation and layout");
    bool unregistered=false;try{await client.GamepadPointerAsync(gamepadGrant.Token,new(0,new(1,1,15,190,130),2));}catch(IOException){unregistered=true;}
    Check(unregistered,"gamepad IPC requires new window registration");
    Check(await client.ReserveBallGlassAsync(gamepadGrant.Token,_=>{})==null,"gamepad glass next generation requires registration");
    await client.RegisterGamepadWindowsAsync(gamepadGrant.Token,2,_=>{});
    await client.ResumeGamepadSharedAsync(gamepadGrant.Token,2,_=>{});
    Check(true,"gamepad shared resume typed IPC fixture");
    bool staleResume=false;try{await client.ResumeGamepadSharedAsync(gamepadGrant.Token,1,_=>{});}catch(IOException){staleResume=true;}
    Check(staleResume,"gamepad shared resume stale generation refused");
    Check(await client.ReserveBallGlassAsync(gamepadGrant.Token,_=>{}) is {BlurLod:3},"gamepad glass next registered generation transport");
    var observedSwitch=await client.ObserveGamepadWindowsAsync(_=>{});
    Check(observedSwitch.Generation==2&&observedSwitch.Layout==1&&observedSwitch.HostPid==(uint)Environment.ProcessId&&observedSwitch.Windows.Length==2&&observedSwitch.Windows[1].Role==GamepadPresentationNodeRole.Selector,"gamepad IPC read-only switched window observation");
    Check((await client.GamepadPointerAsync(gamepadGrant.Token,new(0,new(1,1,15,190,130),2))).Controls[0].Pressed,"gamepad IPC registered new generation accepts fresh sequence");
    bool gamepadWrong=false;try{await client.GamepadPointerAsync(gamepadGrant.Token,new(0,new(2,2,15,260,190),1));}catch(IOException){gamepadWrong=true;}
    bool gamepadRevoked=false;try{await client.ReadGamepadVisualAsync(gamepadGrant.Token);}catch(IOException){gamepadRevoked=true;}
    Check(gamepadWrong&&gamepadRevoked,"gamepad stale layout generation revokes visual scope");
    var arkQueue=new BallPointerQueue();
    Check(arkQueue.Enqueue(1,10,10,0)&&!arkQueue.Enqueue(2,20,20,1)&&!arkQueue.Enqueue(5,20,20,0)&&arkQueue.Enqueue(3,20,20,0)&&arkQueue.TryTake(out var arkDown)&&arkDown.Slot==0,"ark queue rejects cross-window and bubble two finger");
    var sharedWire=new byte[25];sharedWire[0]=2;
    System.Buffers.Binary.BinaryPrimitives.WriteUInt64LittleEndian(sharedWire.AsSpan(1),100);
    System.Buffers.Binary.BinaryPrimitives.WriteUInt64LittleEndian(sharedWire.AsSpan(9),104);
    System.Buffers.Binary.BinaryPrimitives.WriteUInt64LittleEndian(sharedWire.AsSpan(17),108);
    foreach(Func<Task> attempt in new Func<Task>[]{
        async()=>{await client.AcquireBallPresentationAsync(_=>{},sharedWire);},
        async()=>{await client.AcquireDialPresentationAsync(_=>{},sharedWire);},
        async()=>{await client.AcquirePadPresentationAsync(_=>{},sharedWire);},
        async()=>{await client.AcquireArkPresentationAsync(_=>{},sharedWire);},
        async()=>{await client.AcquireGamepadPresentationAsync(_=>{},sharedWire);}
    }){
        bool refused=false;try{await attempt();}catch(IOException){refused=true;}
        Check(refused,"unpackaged shared acquisition rejected over IPC");
    }
    bool connected=false;
    var ballGrant=await client.AcquireBallPresentationAsync(pipe=>connected=pipe.IsConnected);
    Check(connected&&ballGrant.Token!=Guid.Empty&&ballGrant.X==-800&&ballGrant.Y==345,"ball presentation grant transport and coordinates");
    Check((await client.ReadBallVisualAsync(ballGrant.Token)).X==-800,"ball visual read token");
    Check(await client.ObserveSharedBackdropAsync(_=>{})==new NativeSettingsClient.SharedBackdropObservation(15,7,true,true,true),"shared observation typed transport");
    Check(await client.QuerySettingsRuntimeAsync()==NativeSettingsClient.SettingsRuntimeMode.LayoutOnly,"settings runtime typed query");
    foreach(byte invalid in new byte[]{0,4,255}){
        bool rejected=false;try{NativeSettingsClient.DecodeSettingsRuntime(Guid.Empty,new[]{invalid});}catch(IOException){rejected=true;}
        Check(rejected,"settings runtime invalid mode refused "+invalid);
    }
    bool runtimeTokenRejected=false;try{NativeSettingsClient.DecodeSettingsRuntime(Guid.NewGuid(),new byte[]{1});}catch(IOException){runtimeTokenRejected=true;}
    Check(runtimeTokenRejected,"settings runtime token rejected");
    var attemptEvidence=await client.ObserveSharedAttemptsAsync(_=>{});
    Check(attemptEvidence.Length==5&&attemptEvidence[0]==new NativeSettingsClient.SharedAttempt(15,NativeSettingsClient.SharedAttemptStage.Exclusion)&&
        attemptEvidence[1]==new NativeSettingsClient.SharedAttempt(16,NativeSettingsClient.SharedAttemptStage.Offered)&&
        attemptEvidence.Skip(2).All(a=>a.Pid==0&&a.Stage==NativeSettingsClient.SharedAttemptStage.None),"shared attempt typed transport");
    var badAttempt=new byte[26];badAttempt[0]=1;badAttempt[5]=255;
    bool rejectedAttempt=false;try{NativeSettingsClient.DecodeSharedAttempts(Guid.Empty,badAttempt);}catch(IOException){rejectedAttempt=true;}
    Check(rejectedAttempt,"shared attempt malformed stage refused");
    Check(await client.ObserveCaptureInventoryAsync(_=>{})==new NativeSettingsClient.CaptureInventory(1,2,2,2,0,16588800,3,3,0,0,0),"capture inventory typed transport");
    foreach(var role in Enum.GetValues<NativeSettingsClient.SharedObservationRole>()){
        uint id=(uint)role,pid=15+id;
        var expectedObservation=id==2?new NativeSettingsClient.SharedBackdropObservation(0,0,false,false,false):new NativeSettingsClient.SharedBackdropObservation(pid,7+id,id!=4,true,id!=4);
        Check(await client.ObserveRoleSharedBackdropAsync(role,_=>{},pid)==expectedObservation,"scoped shared observation "+role);
    }
    bool mismatch=false;try{await client.ObserveRoleSharedBackdropAsync(NativeSettingsClient.SharedObservationRole.Dial,_=>{},15);}catch(IOException){mismatch=true;}
    Check(mismatch,"scoped shared observation rejects wrong expected PID");
    bool badRole=false;try{await client.ObserveRoleSharedBackdropAsync((NativeSettingsClient.SharedObservationRole)255,_=>{});}catch(ArgumentOutOfRangeException){badRole=true;}
    Check(badRole,"scoped shared observation rejects invalid role");
    var sharedOffer=await client.AcquireSharedBackdropAsync(ballGrant.Token,_=>{});
    Check(sharedOffer is {Generation:7,Width:1920,Height:1080,AdapterLow:123,AdapterHigh:-2,Left:-1920,Top:0,Right:0,Bottom:1080,Texture:100,Frame:104,Revoked:108}&&sharedOffer.Style.BlurLod==3,"shared backdrop synthetic typed IPC offer");
    Check(await client.AcquireSharedBackdropAsync(Guid.NewGuid(),_=>{})==null,"shared backdrop wrong token refusal transport");
    bool invalidShared=false;try{NativeSettingsClient.DecodeSharedBackdropOffer(Guid.Empty,new byte[]{1});}catch(IOException){invalidShared=true;}
    Check(invalidShared,"shared backdrop managed truncation refusal");
    var ballGlass=await client.ReserveBallGlassAsync(ballGrant.Token,_=>{});
    Check(ballGlass is { BlurLod:3,RefractionDip:18,Opacity:1 },"ball glass authoritative style transport");
    Check(await client.ReserveBallGlassAsync(Guid.NewGuid(),_=>{})==null,"ball glass reservation denies wrong lease token");
    bool malformedGlass=false;try{BallGlassStyle.Decode(Guid.Empty,new byte[]{1});}catch(IOException){malformedGlass=true;}
    Check(malformedGlass,"ball glass style rejects truncated reservation");
    var glassObserved=await client.ObserveBallGlassAsync(_=>{});
    Check(glassObserved==new NativeSettingsClient.BallGlassObservation(10,true,true),"ball glass read-only observation typed transport");
    Check((await client.BallPointerAsync(ballGrant.Token,1,1,-800,345)).Pressed,"ball pointer down IPC");
    var draggedBall=await client.BallPointerAsync(ballGrant.Token,2,2,-750,345);
    Check(draggedBall.Moving&&draggedBall.X==-750,"ball pointer drag IPC");
    Check(!(await client.BallPointerAsync(ballGrant.Token,4,3,0,0)).Pressed,"ball pointer cancel IPC");
    bool staleBall=false;try{await client.BallPointerAsync(ballGrant.Token,1,2,-750,345);}catch(IOException){staleBall=true;}
    Check(staleBall,"ball stale pointer rejected");
    var pointers=new BallPointerQueue();
    Check(!pointers.Enqueue(2,0,0)&&pointers.Enqueue(1,0,0),"pointer queue rejects orphan move");
    for(int i=0;i<1000;i++)if(!pointers.Enqueue(2,i,i))throw new Exception("move queue overflow");
    Check(pointers.Count==2&&pointers.Enqueue(3,1000,1000),"pointer queue coalesces moves without dropping up");
    Check(pointers.TryTake(out var p0)&&p0.Phase==1&&pointers.TryTake(out var p1)&&p1.Phase==2&&p1.X==999&&pointers.TryTake(out var p2)&&p2.Phase==3,"pointer queue preserves transition ordering");
    Check(pointers.Enqueue(1,0,0)&&pointers.Enqueue(2,50,50)&&pointers.Enqueue(4,0,0)&&pointers.Count==2,"pointer cancel drops only unsent move");
    pointers.Clear();
    for(int i=0;i<4;i++){if(!pointers.Enqueue(1,0,0)||!pointers.Enqueue(3,0,0))throw new Exception("unexpected queue overflow");}
    Check(!pointers.Enqueue(1,0,0),"pointer queue transition overflow fails closed");
    pointers.Clear();Check(pointers.Count==0&&!pointers.Enqueue(3,0,0),"pointer queue close clears contact");
    Check(pointers.Enqueue(1,0,0)&&pointers.Enqueue(5,10,10),"pointer queue two contact transition");
    for(int i=0;i<1000;i++)if(!pointers.Enqueue(6,i,i))throw new Exception("two move overflow");
    Check(pointers.Count==3&&pointers.Enqueue(7,1000,1000)&&!pointers.Enqueue(2,0,0),"two finger coalescing and remaining contact blocked");
    Check(pointers.TryTake(out var t0)&&t0.Phase==1&&pointers.TryTake(out var t1)&&t1.Phase==5&&pointers.TryTake(out var t2)&&t2.Phase==6&&t2.X==999&&pointers.TryTake(out var t3)&&t3.Phase==7,"two finger transition order");
    Check((await client.BallPointerAsync(ballGrant.Token,1,4,-750,345)).Pressed,"two finger first contact IPC");
    Check((await client.BallPointerAsync(ballGrant.Token,5,5,-740,345)).Moving,"two finger begin IPC");
    Check((await client.BallPointerAsync(ballGrant.Token,6,6,-690,345)).X==-700,"two finger midpoint movement IPC");
    Check(!(await client.BallPointerAsync(ballGrant.Token,7,7,-690,345)).Pressed,"two finger end IPC");
    Check(await client.AudioAsync()==new NativeSettingsClient.AudioState(42,false),"native audio query fixture");
    var centerToken=await client.SubscribeCenterAsync();
    using(var evt=EventWaitHandle.OpenExisting(NativeSettingsClient.CenterEventName(centerToken))){
        Check(evt.WaitOne(1000),"native center named event initial wake");
        Check(await client.TakeCenterEventsAsync(centerToken)==7,"initial state mask");
        Check(await client.TakeCenterEventsAsync(centerToken)==0,"event mask drained");
        await client.AudioAsync(volume:42);
        Check(evt.WaitOne(1000)&&await client.TakeCenterEventsAsync(centerToken)==1,"audio change event wakes client");
        bool wrong=false;try{await client.TakeCenterEventsAsync(Guid.NewGuid());}catch(IOException){wrong=true;}
        Check(wrong,"incorrect event token rejected");
        Check(await client.UnsubscribeCenterAsync(centerToken),"event unsubscribe acknowledged");
        bool gone=false;try{await client.TakeCenterEventsAsync(centerToken);}catch(IOException){gone=true;}
        Check(gone,"released event token rejected");
    }
    Check(await client.AudioAsync(volume:0)==new NativeSettingsClient.AudioState(0,true),"native volume zero fixture");
    Check(await client.AudioAsync(volume:100)==new NativeSettingsClient.AudioState(100,false),"native volume max fixture");
    Check(await client.AudioAsync(mute:true)==new NativeSettingsClient.AudioState(100,true),"native explicit mute fixture");
    Check(await client.AudioAsync(mute:false)==new NativeSettingsClient.AudioState(100,false),"native explicit unmute fixture");
    Check(await client.SystemSwitchesAsync()==0x32,"native energy and rotation state fixture");
    Check(await client.BrightnessAsync()==55,"native brightness read fixture");
    Check(await client.BrightnessAsync(0)==0&&await client.BrightnessAsync(100)==100,"native brightness boundaries fixture");
    Check(await client.MediaCapabilitiesAsync()==31,"native media capability fixture");
    var media=await client.MediaSnapshotAsync();
    Check(media.Capabilities==31&&media.Token!=Guid.Empty&&media.Title=="Fixture player window","native media snapshot title and token");
    Check(!await client.MediaCommandAsync("Toggle",Guid.NewGuid()),"wrong media token rejected");
    Check(await client.MediaCommandAsync("Toggle",media.Token),"media action acknowledged");
    Check(!await client.MediaCommandAsync("Toggle",media.Token),"media token replay rejected");
    var freshMedia=await client.MediaSnapshotAsync();
    Check(freshMedia.Token!=media.Token&&await client.MediaCommandAsync("Release",freshMedia.Token),"media release consumes token");
    Check(!await client.MediaCommandAsync("Next",freshMedia.Token),"released media token rejected");
    using(var closed=new CancellationTokenSource()){
        closed.Cancel();var closedClient=new NativeSettingsClient(suffix,closed.Token);
        bool rejected=false;try{await closedClient.BrightnessAsync(77);}catch(OperationCanceledException){rejected=true;}
        Check(rejected&&await client.BrightnessAsync()==100,"closed UI cannot submit queued brightness request");
    }
    Check(client.DialState()==1,"runtime query hidden");
    Check(client.DialState(true)==3&&client.DialState(true)==3,"runtime show idempotent");
    Check(client.DialState()==3,"runtime query visible");
    Check(client.DialState(false)==1&&client.DialState(false)==1,"runtime hide idempotent");
    Check(client.Read().Revision==first.Revision,"runtime does not change settings revision");
    Check(first.Revision!=Guid.Empty&&first.Document.Count>0,"C# read native BOM snapshot");
    await client.SetOverlayEnabledAsync(0,true,first.Revision);
    var committed=client.Read();
    Check(committed.Document["BallEnabled"]!.GetValue<bool>(),"typed Ball flag persisted");
    var repeatRevision=committed.Revision;
    await client.SetOverlayEnabledAsync(0,true,repeatRevision);
    committed=client.Read();
    Check(committed.Revision==repeatRevision,"repeated explicit flag preserves revision");
    try{await client.SetOverlayEnabledAsync(0,false,first.Revision);throw new Exception("stale component command accepted");}
    catch(IOException e){Check(e.Message.Contains("changed elsewhere"),"typed flag stale rejected");}
    await client.SetOverlayEnabledAsync(1,false,committed.Revision);
    committed=client.Read();
    Check(!committed.Document["ArkProfiles"]![0]!["Options"]!["ArkEnabled"]!.GetValue<bool>()&&!committed.Document["ArkEnabled"]!.GetValue<bool>(),"typed global Ark flag persisted");
    Check(JsonNode.DeepEquals(first.Document["ArkProfiles"]![1],committed.Document["ArkProfiles"]![1]),"global Ark command preserves application profile");
    await client.SetOverlayEnabledAsync(2,false,committed.Revision);
    committed=client.Read();
    Check(!committed.Document["VirtualTouchpad"]!["Enabled"]!.GetValue<bool>(),"typed Pad flag persisted");
    await client.SetOverlayEnabledAsync(3,false,committed.Revision);
    first=client.Read();
    Check(!first.Document["Gamepad"]!["Enabled"]!.GetValue<bool>(),"typed Gamepad flag persisted");
    var document=(JsonObject)first.Document.DeepClone();document["InteropMarker"]=41;
    var second=client.Write(first.Revision,document);
    Check(second!=first.Revision&&client.Read().Document["InteropMarker"]!.GetValue<int>()==41,"C# write and native revision");
    try{client.Write(first.Revision,document);throw new Exception("stale accepted");}
    catch(IOException e){Check(e.Message.Contains("changed elsewhere"),"C# stale rejected");}
    var current=client.Read();document["InteropMarker"]=42;
    var last=client.Write(current.Revision,document,true);
    Check(last!=current.Revision&&client.Read().Document["InteropMarker"]!.GetValue<int>()==42,"C# import acknowledged");
    var raw=JsonNode.Parse("""{"Known":{"A":1,"Unknown":"keep"},"Future":true}""")!.AsObject();
    var before=JsonNode.Parse("""{"Known":{"A":1}}""")!.AsObject();
    var after=JsonNode.Parse("""{"Known":{"A":2}}""")!.AsObject();
    var merge=NativeSettingsClient.Merge(raw,before,after);
    Check(merge["Future"]!.GetValue<bool>()&&merge["Known"]!["Unknown"]!.GetValue<string>()=="keep"&&merge["Known"]!["A"]!.GetValue<int>()==2,"unknown object fields preserved");
    using var pinnedOwner=new NativeOwnerLifetime();
    var pinnedClient=new NativeSettingsClient(suffix,owner:pinnedOwner);
    var pinnedSnapshot=await pinnedClient.ReadAsync();
    Check(pinnedOwner.Owns((uint)server.Id)&&pinnedOwner.IsLive&&pinnedSnapshot.Revision==client.Read().Revision,"native UI pins actual pipe server");
    var ownerExited=new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
    pinnedOwner.Arm(()=>ownerExited.TrySetResult(true));
    Check(!ownerExited.Task.IsCompleted,"native UI exit wait does not fire while live");
    await server.StandardInput.WriteLineAsync("done");await server.StandardInput.FlushAsync();
    await server.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
    Check(await ownerExited.Task.WaitAsync(TimeSpan.FromSeconds(5))&&pinnedOwner.Exited&&pinnedOwner.Token.IsCancellationRequested&&!pinnedOwner.IsLive,"native UI exact owner exit signals and cancels");
    bool oldOwnerDenied=false;
    try{await pinnedClient.ReadAsync();}catch(OperationCanceledException){oldOwnerDenied=true;}
    Check(oldOwnerDenied,"dead owner rejects old session without reconnect");
    Check(server.ExitCode==0,"native verified imported file and original backup");
    server.Dispose();server=null;
    var firstFolder=Directory.CreateDirectory(Path.Combine(folder.FullName,"first"));
    var firstSuffix=suffix+"-first";
    var firstStart=new ProcessStartInfo(args[0]){UseShellExecute=false,RedirectStandardInput=true,RedirectStandardOutput=true,CreateNoWindow=true};
    firstStart.ArgumentList.Add("--managed-first-run");firstStart.ArgumentList.Add(firstFolder.FullName);firstStart.ArgumentList.Add(firstSuffix);
    server=Process.Start(firstStart)??throw new Exception("Native first-run test process failed");
    Check(await server.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(10))=="READY","first-run native endpoint");
    var firstClient=new NativeSettingsClient(firstSuffix);
    bool replacementDenied=false;
    try{await firstClient.ReadAsync(pinnedOwner.BindOrVerify);}catch(IOException){replacementDenied=true;}
    Check(replacementDenied,"old native owner refuses replacement pipe server");
    try{firstClient.DialState(true);throw new Exception("disabled runtime accepted");}
    catch(IOException){Check(true,"disabled runtime rejects show");}
    Check(firstClient.Read().Document.Count==0,"first-run empty sentinel");
    var empty=firstClient.Read();
    bool isolatedRejected=false;
    try{using var isolated=new SettingsStore(firstClient,isolatedManual:true);}catch(IOException){isolatedRejected=true;}
    Check(isolatedRejected&&firstClient.Read().Revision==empty.Revision&&firstClient.Read().Document.Count==0,"isolated UI refuses empty store without initializing");
    using(var firstStore=new SettingsStore(firstClient)){
        Check(firstStore.Value.SchemaVersion>=11&&firstClient.Read().Document.ContainsKey("ArkProfiles"),"managed model writes canonical defaults");
        firstStore.Value.BallSize=74;firstStore.Save();
        Check(firstClient.Read().Document["BallSize"]!.GetValue<double>()==74,"first-run managed store persists edit");
    }
    var initialized=firstClient.Read();
    using(var isolated=new SettingsStore(firstClient,isolatedManual:true)){
        Check(isolated.StorageDirectory.EndsWith(Path.Combine("TouchToysNativeDev","ManualTest"),StringComparison.OrdinalIgnoreCase),"isolated UI storage scope");
        Check(isolated.Value.BallSize==74&&firstClient.Read().Revision==initialized.Revision,"isolated open reads without rewriting");
        Check(!isolated.HasUnsavedNativeChanges,"native model initially clean");
        isolated.Value.BallSize=76;
        Check(isolated.HasUnsavedNativeChanges,"native model detects unsaved edit");
        isolated.Value.BallSize=74;
        isolated.Save();
        Check(!isolated.HasUnsavedNativeChanges&&firstClient.Read().Revision==initialized.Revision,"unchanged isolated save is no-op");
    }
    using(var ui=new SettingsStore(firstClient,isolatedManual:true)){
        var rawBefore=firstClient.Read();
        var concurrent=(JsonObject)rawBefore.Document.DeepClone();
        concurrent["BallSize"]=75;concurrent["ExternalUnknown"]=41;
        firstClient.Write(rawBefore.Revision,concurrent);
        ui.Value.CloseGuardEnabled=!ui.Value.CloseGuardEnabled;ui.Save();
        var saved=firstClient.Read();
        Check(saved.Document["BallSize"]!.GetValue<double>()==75&&saved.Document["ExternalUnknown"]!.GetValue<int>()==41&&
            saved.Document["CloseGuardEnabled"]!.GetValue<bool>()==ui.Value.CloseGuardEnabled,"disjoint stale UI save preserves concurrent field and unknown value");
        ui.Value.BallSize=77;bool refused=false;
        try{ui.Save();}catch(IOException){refused=true;}
        Check(refused&&firstClient.Read().Revision==saved.Revision&&ui.HasUnsavedNativeChanges,"unseen same-field change still conflicts after disjoint save");
        ui.Value.BallSize=74;
        bool resetRefused=false;try{ui.RestoreDefaults();}catch(IOException){resetRefused=true;}
        Check(resetRefused&&firstClient.Read().Revision==saved.Revision,"stale whole-model reset refused");
        var restore=(JsonObject)saved.Document.DeepClone();restore["BallSize"]=74;
        firstClient.Write(saved.Revision,restore);
    }
    initialized=firstClient.Read();
    var oldNested=JsonNode.Parse("""{"O":{"A":1,"B":1},"List":[1],"N":null}""")!.AsObject();
    var desiredNested=JsonNode.Parse("""{"O":{"A":2,"B":1},"List":[1]}""")!.AsObject();
    var newNested=JsonNode.Parse("""{"O":{"A":1,"B":2},"List":[2],"N":null}""")!.AsObject();
    Check(NativeSettingsClient.TryRebase(oldNested,desiredNested,newNested,out var rebasedNested)&&
        rebasedNested["O"]!["A"]!.GetValue<int>()==2&&rebasedNested["O"]!["B"]!.GetValue<int>()==2&&
        rebasedNested["List"]![0]!.GetValue<int>()==2&&!rebasedNested.ContainsKey("N"),"nested disjoint patch preserves arrays and distinguishes null removal");
    desiredNested["List"]=new JsonArray(3);
    Check(!NativeSettingsClient.TryRebase(oldNested,desiredNested,newNested,out _),"concurrent array edits refused");
    using(var presentation=new SettingsStore(firstClient,isolatedManual:true,readOnlyPresentation:true)){
        presentation.Value.BallSize=99;
        foreach(var action in new Action[]{presentation.Save,()=>presentation.RestoreDefaults(),()=>presentation.Import(new Settings())}){
            bool rejected=false;try{action();}catch(InvalidOperationException){rejected=true;}
            Check(rejected,"presentation settings mutation rejected");
        }
        Check(firstClient.Read().Revision==initialized.Revision&&firstClient.Read().Document["BallSize"]!.GetValue<double>()==74,"presentation settings revision and contents unchanged");
    }
    bool legacyRejected=false;
    try{using var conflicting=new SettingsStore(firstFolder.FullName,false,true);}catch(IOException){legacyRejected=true;}
    Check(legacyRejected,"legacy model cannot start while native writer owns file");
    await server.StandardInput.WriteLineAsync("done");await server.StandardInput.FlushAsync();
    await server.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
    Check(server.ExitCode==0,"native parsed full managed defaults and edit");
    using(var legacy=new SettingsStore(firstFolder.FullName,false,true)){
        bool secondRejected=false;
        try{using var conflicting=new SettingsStore(firstFolder.FullName,false,true);}catch(IOException){secondRejected=true;}
        Check(secondRejected,"legacy model holds exclusive lifetime lease");
        legacy.Value.BallSize=75;legacy.Save();
        Check(new SettingsStore(firstFolder.FullName).Value.BallSize==75,"legacy owning model can save");
    }
    using(var next=new SettingsStore(firstFolder.FullName,false,true))Check(next.Value.BallSize==75,"lease released on dispose");
    // Compare the native runtime resource against a freshly normalized managed model.
    var expectedDefaults=new Settings();expectedDefaults.Normalize();
    Check(!expectedDefaults.RunOnlyInTabletMode,"tablet-only managed default off");
    var expectedDocument=System.Text.Json.JsonSerializer.SerializeToNode(expectedDefaults)!.AsObject();
    foreach(var sentinel in new[]{false,true}){
        var nativeFolder=Directory.CreateDirectory(Path.Combine(folder.FullName,sentinel?"native-sentinel":"native-missing"));
        var nativeSuffix=suffix+(sentinel?"-sentinel":"-native");
        if(sentinel)File.WriteAllText(Path.Combine(nativeFolder.FullName,"settings.json"),"  {}  ",new UTF8Encoding(true));
        var nativeStart=new ProcessStartInfo(args[0]){UseShellExecute=false,RedirectStandardInput=true,RedirectStandardOutput=true,CreateNoWindow=true};
        nativeStart.ArgumentList.Add("--native-first-run");nativeStart.ArgumentList.Add(nativeFolder.FullName);nativeStart.ArgumentList.Add(nativeSuffix);
        server=Process.Start(nativeStart)??throw new Exception("Native default test process failed");
        Check(await server.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(10))=="READY",sentinel?"native sentinel endpoint":"native missing-file endpoint");
        var nativeClient=new NativeSettingsClient(nativeSuffix);
        var actual=nativeClient.Read();
        Check(JsonNode.DeepEquals(actual.Document,expectedDocument),sentinel?"sentinel upgrade matches normalized managed defaults":"native initial resource matches normalized managed defaults");
        Check(actual.Document["RunOnlyInTabletMode"]!.GetValue<bool>()==false,"native tablet-only default off");
        using(var compatibility=new SettingsStore(nativeClient)){
            Check(nativeClient.Read().Revision==actual.Revision,"managed open of native defaults does not rewrite");
            compatibility.Value.BallSize=74;compatibility.Save();
            Check(nativeClient.Read().Document["BallSize"]!.GetValue<double>()==74,"managed edit of native defaults");
        }
        await server.StandardInput.WriteLineAsync("done");await server.StandardInput.FlushAsync();
        await server.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
        Check(server.ExitCode==0,"native parser reads edited native defaults");
        server.Dispose();server=null;
    }
}catch(Exception failure){
    Console.Error.WriteLine("Fixture failed before cleanup: "+failure);
    throw;
}finally{
    if(server!=null){if(!server.HasExited){server.Kill();await server.WaitForExitAsync();}server.Dispose();}
    for(int retry=0;;retry++){
        try{folder.Delete(true);break;}
        catch(IOException) when(retry<5){await Task.Delay(100);}
    }
}