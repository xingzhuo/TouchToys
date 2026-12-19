using System.Diagnostics;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Microsoft.Win32.SafeHandles;
using TouchAssistant.Native;

internal static class BallAcceptanceObserver {

    private const string BallTitle="TouchToys Native Ball";
    private const string BallClass="TouchToys.Ball.Presentation.";
    private const string ControllerTitle="TouchToys Native TEST - Leased ball presentation";
    private static readonly JsonSerializerOptions Json=new(){WriteIndented=true};
    internal sealed record Identity(int Pid,long StartedUtcTicks,string? Image,long PrivateBytes,long WorkingSetBytes,int Handles,int Threads);
    internal sealed record Surface(int Pid,string Hwnd,string Class,string Title,bool Visible,int Left,int Top,int Right,int Bottom);
    internal sealed record Evidence(string Phase,DateTime CapturedUtc,Identity Native,Identity? Host,
        string OriginalHash,string IsolatedHash,bool Guard,NativeSettingsClient.BallPresentationSnapshot State,
        Surface[] Windows,string[] Failures,GlassEvidence? Glass=null,SharedEvidence? Shared=null);
    internal sealed record SharedEvidence(NativeSettingsClient.SharedBackdropObservation Demand,uint Prepared,uint Presented);
    internal sealed record GlassEvidence(NativeSettingsClient.BallGlassObservation Reservation,bool CaptureClaim,
        string? ManagedHwnd,bool FirstPresented,bool Layered,bool Region,bool Excluded,uint Generation=0,int WheelPhase=0,int Width=0,int Height=0);
    internal static SharedEvidence ReadShared(NativeSettingsClient.SharedBackdropObservation demand,GlassEvidence glass,string role="Ball"){
        if(glass.ManagedHwnd==null)return new(demand,0,0);
        nint hwnd=unchecked((nint)ulong.Parse(glass.ManagedHwnd,System.Globalization.NumberStyles.HexNumber));
        uint Marker(string name){
            ulong value=unchecked((ulong)ReadProperty(hwnd,name));
            if(value>uint.MaxValue)throw new IOException("Invalid shared Ball marker.");
            return (uint)value;
        }
        return new(demand,Marker($"TouchToys.Atrium.{role}.SharedPrepared.v1"),Marker($"TouchToys.Atrium.{role}.SharedPresent.v1"));
    }
    internal static string[] ValidateShared(string phase,Identity? host,GlassEvidence? glass,SharedEvidence? current,Evidence? previous,string role="Ball"){
        var errors=new List<string>();
        void Need(bool yes,string message){if(!yes)errors.Add(message);}
        if(glass==null||current==null)return ["Shared capture observation unavailable."];
        if(phase=="shared-post"){
            Need(current==new SharedEvidence(new(0,0,false,false,false),0,0),"Shared demand or marker remains.");
            Need(glass.Reservation.OwnerPid==0&&!glass.Reservation.Live&&glass.ManagedHwnd==null&&!glass.FirstPresented,"Original exclusive reservation or managed HWND remains.");
            Need(previous!=null&&(role=="Ball"?previous.Phase is "shared" or "shared-wheel-open" or "shared-wheel-closed":role=="Pad"?previous.Phase is "shared" or "shared-resized":previous.Phase=="shared")&&previous.Failures.Length==0&&previous.Shared is {Demand.Live:true,Presented:>0},"Prior successful shared frame evidence missing.");
            return errors.ToArray();
        }
        Need(host!=null&&current.Demand.OwnerPid==(uint)host.Pid&&current.Demand.Generation>0&&current.Demand.Live&&current.Demand.Published&&current.Demand.LocalCapture,"Backend live local capture publication to exact host missing.");
        Need(glass.Reservation.OwnerPid==0&&!glass.Reservation.Live&&!glass.Reservation.NativeQuiescent,"Shared mode incorrectly holds exclusive consumer capture or backend is idle.");
        Need(glass.CaptureClaim&&glass.ManagedHwnd!=null&&glass.FirstPresented&&glass.Generation>0&&!glass.Layered&&glass.Region&&glass.Excluded,"Current nonlayered excluded surface missing.");
        Need(current.Prepared==1&&current.Presented==current.Demand.Generation&&current.Presented>0,"Current shared frame generation does not match backend.");
        if(role!="Ball"){
            Need(glass.WheelPhase==0&&glass.Width>0&&glass.Height>0,"Unexpected Ball wheel marker or invalid canvas.");
            if(phase=="shared-resized"){
                Need(role=="Pad"&&previous?.Phase is "shared" or "shared-resized"&&previous.Failures.Length==0,"Prior shared Pad resize evidence missing.");
                Need(host!=null&&previous?.Host!=null&&Same(host,previous.Host),"Shared Pad host changed.");
                Need(current.Demand.Generation==previous?.Shared?.Demand.Generation,"Shared Pad channel changed.");
                if(previous?.Glass is {FirstPresented:true} prior){
                    Need(glass.ManagedHwnd==prior.ManagedHwnd&&glass.Generation==prior.Generation,"Shared Pad HWND or composition changed.");
                    Need(glass.Width!=prior.Width||glass.Height!=prior.Height,"Shared Pad dimensions unchanged.");
                }else Need(false,"Prior shared Pad frame unavailable.");
            }
            return errors.ToArray();
        }
        if(phase is "shared-wheel-open" or "shared-wheel-closed"){
            bool opening=phase=="shared-wheel-open";
            Need(previous!=null&&previous.Failures.Length==0&&(opening?previous.Phase is "shared" or "shared-wheel-closed":previous.Phase=="shared-wheel-open"),"Prior shared wheel phase missing.");
            Need(host!=null&&previous?.Host!=null&&Same(host,previous.Host),"Shared host changed during wheel.");
            Need(current.Demand.Generation==previous?.Shared?.Demand.Generation,"Shared channel generation changed during wheel.");
            Need(glass.WheelPhase==(opening?3:1),"Expected settled shared wheel frame.");
            if(previous?.Glass is { } prior){
                Need(glass.ManagedHwnd==prior.ManagedHwnd&&glass.Generation==prior.Generation,"Wheel changed shared composition or HWND.");
                Need(prior.WheelPhase==(opening?1:3)&&glass.Width>0&&glass.Height>0&&(opening?glass.Width>prior.Width&&glass.Height>prior.Height:glass.Width<prior.Width&&glass.Height<prior.Height),"Expected shared compact/expanded canvas.");
            }else Need(false,"Prior shared glass frame unavailable.");
        }else Need(glass.WheelPhase==1,"Collapsed shared frame missing.");
        return errors.ToArray();
    }
    private const string WheelPresentProperty="TouchToys.Atrium.Ball.WheelPresent.v1";
    private const string FirstPresentProperty="TouchToys.Atrium.Ball.FirstPresent.v1";
    [DllImport("user32.dll",EntryPoint="GetWindowLongPtrW",SetLastError=true)] private static extern nint ReadStyle(nint hwnd,int index);
    [DllImport("user32.dll",EntryPoint="GetPropW",CharSet=CharSet.Unicode,ExactSpelling=true)] internal static extern nint ReadProperty(nint hwnd,string name);
    [DllImport("user32.dll")] private static extern int GetWindowRgn(nint hwnd,nint region);
    [DllImport("gdi32.dll")] private static extern nint CreateRectRgn(int l,int t,int r,int b);
    [DllImport("gdi32.dll")] private static extern bool DeleteObject(nint region);
    [DllImport("user32.dll")] private static extern bool GetWindowDisplayAffinity(nint hwnd,out uint affinity);
    [DllImport("kernel32.dll",EntryPoint="OpenEventW",CharSet=CharSet.Unicode,ExactSpelling=true,SetLastError=true)]
    private static extern SafeWaitHandle OpenEvent(uint access,bool inherit,string name);
    internal static bool CaptureClaim(){
        using var e=OpenEvent(0x100000,false,@"Local\TouchToys.Atrium.CaptureOwner.v1");
        if(!e.IsInvalid)return true;
        int error=Marshal.GetLastPInvokeError();
        if(error==2)return false;
        throw new System.ComponentModel.Win32Exception(error,"Cannot verify capture ownership object.");
    }
    internal static (bool Layered,bool Region,bool AffinityKnown,bool Excluded,uint Attached,uint Presented) ReadArkSurface(Surface w,bool gamepad=false){
        nint hwnd=unchecked((nint)ulong.Parse(w.Hwnd,System.Globalization.NumberStyles.HexNumber));
        Marshal.SetLastPInvokeError(0);var style=ReadStyle(hwnd,-20);
        if(style==0&&Marshal.GetLastPInvokeError()!=0)throw new IOException("Cannot read Ark HWND style.");
        var region=CreateRectRgn(0,0,0,0);if(region==0)throw new IOException("Cannot allocate observation region.");
        bool hasRegion;try{hasRegion=GetWindowRgn(hwnd,region)>1;}finally{DeleteObject(region);}
        bool known=GetWindowDisplayAffinity(hwnd,out uint affinity);
        uint Marker(string name){ulong value=unchecked((ulong)ReadProperty(hwnd,name));if(value>uint.MaxValue)throw new IOException("Invalid Ark marker.");return (uint)value;}
        return ((style&0x80000)!=0,hasRegion,known,known&&affinity==0x11,Marker(gamepad?"TouchToys.Atrium.Gamepad.Attached.v1":"TouchToys.Atrium.Ark.Attached.v1"),Marker(gamepad?"TouchToys.Atrium.Gamepad.FirstPresent.v1":"TouchToys.Atrium.Ark.FirstPresent.v1"));
    }
    internal static GlassEvidence ReadGlass(NativeSettingsClient.BallGlassObservation reservation,Surface[] windows,bool dial=false,bool pad=false){
        if(dial&&pad)throw new ArgumentException("Select one glass component.");
        string managedClass=pad?"TouchToys.Touchpad.":dial?"TouchToys.VirtualDial.":BallClass;
        string managedTitle=pad?"TouchToys Native TEST - Touchpad presentation":dial?"TouchToys Native TEST - Dial presentation":"TouchToys Native TEST - Ball presentation";
        var managed=windows.Where(w=>w.Class.StartsWith(managedClass,StringComparison.Ordinal)&&w.Title==managedTitle&&w.Visible).ToArray();
        bool claim=CaptureClaim();
        if(managed.Length!=1)return new(reservation,claim,null,false,false,false,false);
        var w=managed[0];nint hwnd=unchecked((nint)ulong.Parse(w.Hwnd,System.Globalization.NumberStyles.HexNumber));
        Marshal.SetLastPInvokeError(0);var style=ReadStyle(hwnd,-20);
        if(style==0&&Marshal.GetLastPInvokeError()!=0)throw new IOException("Cannot read Ball HWND style.");
        nint region=CreateRectRgn(0,0,0,0);if(region==0)throw new IOException("Cannot allocate observation region.");
        bool hasRegion;
        try{hasRegion=GetWindowRgn(hwnd,region)>1;}finally{DeleteObject(region);}
        ulong marker=unchecked((ulong)ReadProperty(hwnd,pad?"TouchToys.Atrium.Pad.FirstPresent.v1":dial?"TouchToys.Atrium.Dial.FirstPresent.v1":FirstPresentProperty));
        uint generation=marker<=uint.MaxValue?(uint)marker:0;
        return new(reservation,claim,w.Hwnd,generation!=0,(style&0x80000)!=0,hasRegion,
            GetWindowDisplayAffinity(hwnd,out uint affinity)&&affinity==0x11,generation,(int)ReadProperty(hwnd,WheelPresentProperty),w.Right-w.Left,w.Bottom-w.Top);
    }
    internal static string[] ValidateGlass(string phase,Identity? host,GlassEvidence? current,Evidence? previous){
        var errors=new List<string>();
        void Need(bool yes,string message){if(!yes)errors.Add(message);}
        Need(current!=null,"Glass observation unavailable.");
        if(current==null)return errors.ToArray();
        if(phase is "glass" or "glass-resumed" or "glass-wheel-open" or "glass-wheel-closed"){
            Need(host!=null&&current.Reservation.OwnerPid==(uint)host.Pid&&current.Reservation.Live&&current.Reservation.NativeQuiescent,"Native capture reservation is not held by the exact live Ball host.");
            Need(current.CaptureClaim,"Capture ownership object missing.");
            Need(current.ManagedHwnd!=null&&current.FirstPresented&&current.Generation>0&&!current.Layered&&current.Region&&current.Excluded,"No independently observed first-present nonlayered glass HWND with region and capture exclusion.");
            if(phase is "glass-wheel-open" or "glass-wheel-closed"){
                bool opening=phase=="glass-wheel-open";
                Need(previous!=null&&previous.Failures.Length==0&&(opening?previous.Phase is "glass" or "glass-resumed" or "glass-wheel-closed":previous.Phase=="glass-wheel-open"),"Prior wheel phase evidence missing.");
                Need(current.WheelPhase==(opening?3:1),"Settled wheel frame not presented.");
                Need(host!=null&&previous?.Host!=null&&Same(host,previous.Host),"Glass host changed during wheel animation.");
                if(previous?.Glass is { } prior){
                    Need(current.Generation==prior.Generation&&current.ManagedHwnd==prior.ManagedHwnd,"Wheel changed composition generation or HWND.");
                    Need(prior.WheelPhase==(opening?1:3)&&current.Width>0&&current.Height>0&&
                        (opening?current.Width>prior.Width&&current.Height>prior.Height:current.Width<prior.Width&&current.Height<prior.Height),"Expected compact/expanded canvas change.");
                }else Need(false,"Prior glass frame unavailable.");
            }else Need(current.WheelPhase==1,"Collapsed glass frame not presented.");
            if(phase=="glass-resumed"){
                Need(previous?.Phase is "glass" or "glass-resumed","Prior glass evidence missing.");
                Need(previous?.Glass is {FirstPresented:true} prior&&prior.Generation<uint.MaxValue&&current.Generation==prior.Generation+1&&current.ManagedHwnd==prior.ManagedHwnd,"Expected exactly one new first-present generation on the same HWND.");
                Need(host!=null&&previous?.Host!=null&&Same(host,previous.Host),"Glass host changed during resume.");
            }
        }else if(phase=="glass-post"){
            Need(current.Reservation.OwnerPid==0&&!current.Reservation.Live&&current.ManagedHwnd==null&&!current.FirstPresented,"Original glass reservation or HWND remains.");
            Need(previous?.Phase is "glass" or "glass-resumed" or "glass-wheel-open" or "glass-wheel-closed"&&previous.Glass?.FirstPresented==true&&previous.Failures.Length==0,"Prior successful glass evidence missing.");
            // Native restoration may immediately reacquire capture. Do not
            // require the global capture object to disappear in this phase.
        }
        return errors.ToArray();
    }
    [StructLayout(LayoutKind.Sequential)] private struct Rect{internal int Left,Top,Right,Bottom;}
    private delegate bool EnumProc(nint hwnd,nint state);
    [DllImport("user32.dll")] private static extern bool EnumWindows(EnumProc callback,nint state);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint hwnd,out uint pid);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] private static extern int GetClassName(nint hwnd,StringBuilder value,int max);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] private static extern int GetWindowText(nint hwnd,StringBuilder value,int max);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(nint hwnd);
    [DllImport("user32.dll")] private static extern bool GetWindowRect(nint hwnd,out Rect rect);
    [DllImport("kernel32.dll",SetLastError=true)] private static extern bool GetNamedPipeServerProcessId(SafePipeHandle pipe,out uint pid);
    [DllImport("kernel32.dll",SetLastError=true)] private static extern SafeProcessHandle OpenProcess(uint access,bool inherit,int pid);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)]
    private static extern bool QueryFullProcessImageName(SafeProcessHandle process,int flags,StringBuilder name,ref int size);
    private static string ImagePath(int pid){
        using var handle=OpenProcess(0x1000,false,pid);
        if(handle.IsInvalid)throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error(),"Cannot verify process identity.");
        var name=new StringBuilder(32768);int size=name.Capacity;
        if(!QueryFullProcessImageName(handle,0,name,ref size))
            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error(),"Cannot verify process image.");
        return name.ToString();
    }
    internal static Identity ProcessIdentity(int pid){
        using var p=Process.GetProcessById(pid);
        if(p.SessionId!=Process.GetCurrentProcess().SessionId)throw new IOException("Process belongs to another session.");
        var path=ImagePath(pid);
        return new(pid,p.StartTime.ToUniversalTime().Ticks,path,p.PrivateMemorySize64,p.WorkingSet64,p.HandleCount,p.Threads.Count);
    }
    internal static bool Same(Identity a,Identity b)=>a.Pid==b.Pid&&a.StartedUtcTicks==b.StartedUtcTicks&&string.Equals(a.Image,b.Image,StringComparison.OrdinalIgnoreCase);
    internal static bool Exited(Identity identity){
        try{return !Same(identity,ProcessIdentity(identity.Pid));}
        catch(ArgumentException){return true;}
    }
    internal static bool GuardExists()=>TouchAssistant.Native.PresentationProcessGuard.AnyExists();
    internal static string HashFile(string path){
        if(!File.Exists(path))return "MISSING";
        using var stream=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete);
        return Convert.ToHexString(SHA256.HashData(stream));
    }
    internal static Surface[] Windows(int nativePid,string nativeTitle=BallTitle,string managedClass=BallClass,string controllerTitle=ControllerTitle){
        var windows=new List<Surface>();
        EnumProc callback=(hwnd,_)=>{
            GetWindowThreadProcessId(hwnd,out uint pid);
            var cls=new StringBuilder(256);var title=new StringBuilder(512);
            GetClassName(hwnd,cls,cls.Capacity);GetWindowText(hwnd,title,title.Capacity);
            string name=cls.ToString(),caption=title.ToString();
            if((pid==(uint)nativePid&&caption==nativeTitle)||name.StartsWith(managedClass,StringComparison.Ordinal)||caption==controllerTitle){
                if(GetWindowRect(hwnd,out var r))windows.Add(new((int)pid,hwnd.ToString("X"),name,caption,IsWindowVisible(hwnd),r.Left,r.Top,r.Right,r.Bottom));
            }
            return true;
        };
        if(!EnumWindows(callback,0))throw new IOException("Window enumeration failed.");
        return windows.ToArray();
    }
    internal static string[] Validate(string phase,Identity native,Identity? host,string original,string isolated,
        bool guard,NativeSettingsClient.BallPresentationSnapshot state,Surface[] windows,Evidence? previous,bool previousHostExited,
        string nativeTitle=BallTitle,string managedClass=BallClass,string controllerTitle=ControllerTitle){
        var failures=new List<string>();
        void Require(bool ok,string message){if(!ok)failures.Add(message);}
        var nativeBall=windows.Where(w=>w.Pid==native.Pid&&w.Title==nativeTitle).ToArray();
        var managed=windows.Where(w=>w.Class.StartsWith(managedClass,StringComparison.Ordinal)).ToArray();
        var controllers=windows.Where(w=>w.Title==controllerTitle).ToArray();
        Require(nativeBall.Length==1,"Expected exactly one tagged native overlay HWND.");
        Require(state.Enabled,"Native overlay is not enabled.");
        Require(original!="MISSING"&&isolated!="MISSING","Original and isolated configuration files must exist.");
        if(phase is "leased" or "resumed" or "pad-resized"){
            Require(state.Leased&&!state.Visible&&!state.WheelOpen,"Native overlay snapshot is not exclusively leased.");
            Require(nativeBall.All(w=>!w.Visible),"Native overlay HWND is still visible.");
            Require(guard,"Presentation guard missing.");
            Require(host!=null&&managed.Length==1&&managed[0].Visible&&managed[0].Pid==host.Pid,"Expected one visible managed overlay owned by the host.");
            Require(host!=null&&controllers.Length==1&&controllers[0].Pid==host.Pid&&controllers[0].Visible,"Expected matching visible presentation controller.");
        }else{
            Require(!state.Leased&&state.Visible&&!state.WheelOpen,"Native overlay snapshot is not restored and idle.");
            Require(nativeBall.Length==1&&nativeBall[0].Visible,"Native overlay HWND is not visible.");
            Require(!guard&&host==null&&managed.Length==0&&controllers.Length==0,"Old presentation host/window/guard remains.");
        }
        if(phase!="pre"){
            Require(previous!=null&&(phase=="leased"?previous.Phase=="pre":phase=="pad-resized"?previous.Phase is "glass" or "glass-resized":phase=="resumed"?previous.Phase is "glass" or "glass-resumed" or "glass-wheel-open" or "glass-wheel-closed":previous.Phase is "leased" or "glass" or "glass-resumed" or "glass-wheel-open" or "glass-wheel-closed" or "glass-resized")&&previous.Failures.Length==0,"Previous phase evidence missing or failed.");
            if(previous!=null){
                Require(Same(native,previous.Native),"Native owner changed between phases.");
                Require(nativeBall.Select(w=>w.Hwnd).SequenceEqual(previous.Windows.Where(w=>w.Pid==native.Pid&&w.Title==nativeTitle).Select(w=>w.Hwnd)),"Original native HWND changed.");
                Require(original==previous.OriginalHash&&isolated==previous.IsolatedHash,"Configuration hash changed.");
            }
            if(phase=="post")Require(previous?.Host!=null&&previousHostExited,"Prior presentation process exit not observed.");
        }
        return failures.ToArray();
    }
    internal static void VerifyPipeOwner(NamedPipeClientStream pipe,int nativePid){
        if(!GetNamedPipeServerProcessId(pipe.SafePipeHandle,out uint pid)||pid!=(uint)nativePid)
            throw new IOException("Connected pipe owner does not match the requested native PID.");
    }
    internal static async Task<int> RunAsync(string[] args){
        if(args.Length==2&&args[1]=="--help"){
            Console.WriteLine("--observe-ball pre <native-pid> | --observe-ball leased <native-pid> <pre.json> | --observe-ball post <native-pid> <leased.json> | --observe-ball glass <native-pid> <pre.json> | --observe-ball glass-resumed <native-pid> <glass-or-resumed.json> | --observe-ball glass-wheel-open <native-pid> <collapsed.json> | --observe-ball glass-wheel-closed <native-pid> <open.json> | --observe-ball glass-post <native-pid> <last-glass.json> | --observe-ball shared <native-pid> <pre.json> | --observe-ball shared-wheel-open <native-pid> <collapsed.json> | --observe-ball shared-wheel-closed <native-pid> <open.json> | --observe-ball shared-post <native-pid> <last-shared.json>");
            return 0;
        }
        if(args.Length is <3 or >4||args[1] is not ("pre" or "leased" or "post" or "glass" or "glass-resumed" or "glass-wheel-open" or "glass-wheel-closed" or "glass-post" or "shared" or "shared-wheel-open" or "shared-wheel-closed" or "shared-post")||!int.TryParse(args[2],out int nativePid)||nativePid<=0||(args[1]=="pre"?args.Length!=3:args.Length!=4)){
            Console.Error.WriteLine("Invalid observation arguments; use --observe-ball --help.");return 2;
        }
        try{
            string phase=args[1];
            Evidence? previous=args.Length==4?JsonSerializer.Deserialize<Evidence>(File.ReadAllText(args[3]),Json):null;
            var native=ProcessIdentity(nativePid);
            var local=Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            var originalPath=Path.Combine(local,"TouchAssistant","settings.json");
            var isolatedPath=Path.Combine(local,"TouchToysNativeDev","ManualTest","settings.json");
            var original=HashFile(originalPath);var isolated=HashFile(isolatedPath);
            var client=new NativeSettingsClient(".ManualNativeTest");
            void VerifyPipe(NamedPipeClientStream pipe)=>VerifyPipeOwner(pipe,nativePid);
            var state=await client.QueryBallPresentationAsync(VerifyPipe);
            var windows=Windows(nativePid);
            var managed=windows.Where(w=>w.Class.StartsWith(BallClass,StringComparison.Ordinal)).Select(w=>w.Pid).Distinct().ToArray();
            Identity? host=managed.Length==1?ProcessIdentity(managed[0]):null;
            var guard=GuardExists();
            var later=await client.QueryBallPresentationAsync(VerifyPipe);
            var basePhase=phase is "glass" or "shared"?"leased":phase is "glass-resumed" or "glass-wheel-open" or "glass-wheel-closed" or "shared-wheel-open" or "shared-wheel-closed"?"resumed":phase is "glass-post" or "shared-post"?"post":phase;
            var normalizedPrevious=previous?.Phase.StartsWith("shared",StringComparison.Ordinal)==true?previous with{Phase="glass"+previous.Phase.Substring(6)}:previous;
            var failures=Validate(basePhase,native,host,original,isolated,guard,state,windows,normalizedPrevious,
                previous?.Host!=null&&Exited(previous.Host)).ToList();
            GlassEvidence? glass=null;SharedEvidence? shared=null;
            if(phase is "glass" or "glass-resumed" or "glass-wheel-open" or "glass-wheel-closed" or "glass-post"){
                glass=ReadGlass(await client.ObserveBallGlassAsync(VerifyPipe),windows);
                failures.AddRange(ValidateGlass(phase,host,glass,previous));
                var repeated=ReadGlass(await client.ObserveBallGlassAsync(VerifyPipe),Windows(nativePid));
                if(repeated!=glass)failures.Add("Glass state changed during sample.");
            }
            if(phase is "shared" or "shared-wheel-open" or "shared-wheel-closed" or "shared-post"){
                glass=ReadGlass(await client.ObserveBallGlassAsync(VerifyPipe),windows);
                shared=ReadShared(await client.ObserveRoleSharedBackdropAsync(NativeSettingsClient.SharedObservationRole.Ball,VerifyPipe,checked((uint)(host?.Pid??previous?.Host?.Pid??0))),glass);
                failures.AddRange(ValidateShared(phase,host,glass,shared,previous));
                var repeatedGlass=ReadGlass(await client.ObserveBallGlassAsync(VerifyPipe),Windows(nativePid));
                var repeatedShared=ReadShared(await client.ObserveRoleSharedBackdropAsync(NativeSettingsClient.SharedObservationRole.Ball,VerifyPipe,checked((uint)(host?.Pid??previous?.Host?.Pid??0))),repeatedGlass);
                if(repeatedGlass!=glass||repeatedShared!=shared)failures.Add("Shared state changed during sample.");
            }
            if(later!=state||!Same(native,ProcessIdentity(nativePid))||GuardExists()!=guard||
                !windows.SequenceEqual(Windows(nativePid))||HashFile(originalPath)!=original||HashFile(isolatedPath)!=isolated)
                failures.Add("State changed during sample; repeat after the component becomes idle.");
            var report=new Evidence(phase,DateTime.UtcNow,native,host,original,isolated,guard,state,windows,failures.ToArray(),glass,shared);
            Console.WriteLine(JsonSerializer.Serialize(report,Json));
            return failures.Count==0?0:1;
        }catch(Exception error){Console.Error.WriteLine("Observation failed: "+error.Message);return 2;}
    }
    internal static void Test(Action<bool,string> check){
        var n=new Identity(1,1,null,0,0,0,0);var h=new Identity(2,2,null,0,0,0,0);
        var native=new Surface(1,"1","TouchToys.Native.Overlay",BallTitle,true,0,0,100,100);
        var managed=new Surface(2,"2",BallClass+"fixture","",true,0,0,100,100);
        var controller=new Surface(2,"3","fixture",ControllerTitle,true,0,0,100,100);
        var pre=new Evidence("pre",DateTime.UtcNow,n,null,"A","B",false,new(50,50,true,true,false,false),[native],[]);
        var leased=new Evidence("leased",DateTime.UtcNow,n,h,"A","B",true,new(50,50,true,false,false,true),[native with{Visible=false},managed,controller],[]);
        check(Validate("pre",n,null,"A","B",false,pre.State,pre.Windows,null,false).Length==0,"observer pre conditions");
        check(Validate("leased",n,h,"A","B",true,leased.State,leased.Windows,pre,false).Length==0,"observer exclusive visibility conditions");
        check(Validate("leased",n,h,"A","B",true,leased.State,[native,managed,controller],pre,false).Length>0,"observer detects dual visible ball");
        check(Validate("post",n,null,"A","B",false,pre.State,pre.Windows,leased,true).Length==0,"observer restored conditions");
        check(Validate("post",n,null,"A","changed",false,pre.State,pre.Windows,leased,false).Length>=2,"observer detects config mutation and missing exit proof");
        check(Validate("post",n with{StartedUtcTicks=3},null,"A","B",false,pre.State,pre.Windows,leased,true).Length>0,"observer rejects changed native owner");
        check(Validate("post",n with{Image="different.exe"},null,"A","B",false,pre.State,pre.Windows,leased,true).Length>0,"observer rejects changed native image");
        var glass=new GlassEvidence(new(2,true,true),true,"2",true,false,true,true,1,1,80,80);
        var glassEvidence=leased with{Phase="glass",Glass=glass};
        check(ValidateGlass("glass",h,glass,pre).Length==0,"glass observer requires real first present and native reservation");
        check(ValidateGlass("glass",h,glass with{FirstPresented=false},pre).Length>0,"glass observer rejects missing native first present");
        check(ValidateGlass("glass",h,glass with{Layered=true},pre).Length>0,"glass observer rejects layered fallback");
        check(ValidateGlass("glass",h,glass with{Reservation=new(3,true,true)},pre).Length>0,"glass observer rejects wrong capture owner");
        check(ValidateGlass("glass",h,glass with{CaptureClaim=false},pre).Length>0,"glass observer rejects missing capture claim");
        check(ValidateGlass("glass",h,glass with{Excluded=false},pre).Length>0,"glass observer requires capture exclusion");
        check(Validate("post",n,null,"A","B",false,pre.State,pre.Windows,glassEvidence,true).Length==0,"glass observer original HWND restoration");
        check(ValidateGlass("glass-post",null,new(new(0,false,false),true,null,false,false,false,false),glassEvidence).Length==0,"glass post allows native capture restored");
        check(ValidateGlass("glass-post",null,new(new(2,false,true),true,null,false,false,false,false),glassEvidence).Length>0,"glass post rejects outstanding reservation");
        var open=glass with{WheelPhase=3,Width=232,Height=232};
        var openEvidence=glassEvidence with{Phase="glass-wheel-open",Glass=open};
        check(ValidateGlass("glass-wheel-open",h,open,glassEvidence).Length==0,"wheel glass open same generation and expanded canvas");
        check(ValidateGlass("glass-wheel-open",h,open with{Generation=2},glassEvidence).Length>0,"wheel glass rejects replacement composition");
        check(ValidateGlass("glass-wheel-open",h,open with{WheelPhase=2},glassEvidence).Length>0,"wheel glass rejects unsettled frame");
        check(ValidateGlass("glass-wheel-closed",h,glass,openEvidence).Length==0,"wheel glass closed same generation and compact canvas");
        check(ValidateGlass("glass-wheel-closed",h,glass with{Width=232,Height=232},openEvidence).Length>0,"wheel glass rejects untrimmed canvas");
        var resumed=glass with{Generation=2};
        check(Validate("resumed",n,h,"A","B",true,leased.State,leased.Windows,glassEvidence,false).Length==0&&ValidateGlass("glass-resumed",h,resumed,glassEvidence).Length==0,"glass resumed verifies new first-present generation");
        check(ValidateGlass("glass-resumed",h,glass,glassEvidence).Length>0,"glass resumed rejects old first-present generation");
        check(ValidateGlass("glass-resumed",h,resumed with{ManagedHwnd="4"},glassEvidence).Length>0,"glass resumed rejects changed HWND");
        check(ValidateGlass("glass-resumed",h with{StartedUtcTicks=3},resumed,glassEvidence).Length>0,"glass resumed rejects changed host");
        check(ValidateGlass("glass-post",null,new(new(0,false,false),true,null,false,false,false,false),glassEvidence with{Phase="glass-resumed",Glass=resumed}).Length==0,"glass post accepts resumed evidence");
        var sharedGlass=glass with{Reservation=new(0,false,false)};
        var shared=new SharedEvidence(new(2,7,true,true,true),1,7);
        var sharedPrior=glassEvidence with{Phase="shared",Glass=sharedGlass,Shared=shared};
        check(ValidateShared("shared",h,sharedGlass,shared,pre).Length==0,"shared observer exact current backend publication");
        check(ValidateShared("shared",h,glass,shared,pre).Length>0,"shared observer rejects exclusive capture");
        check(ValidateShared("shared",h,sharedGlass,shared with{Demand=shared.Demand with{Published=false}},pre).Length>0,"shared observer rejects unpublished frame");
        check(ValidateShared("shared",h,sharedGlass,shared with{Presented=6},pre).Length>0,"shared observer rejects stale channel generation");
        check(ValidateShared("shared",h,sharedGlass,shared with{Prepared=0},pre).Length>0,"shared observer requires prepared marker");
        check(ValidateShared("shared",h,sharedGlass,shared with{Demand=shared.Demand with{OwnerPid=3}},pre).Length>0,"shared observer exact host identity");
        var sharedOpen=sharedGlass with{WheelPhase=3,Width=232,Height=232};
        var sharedOpenPrior=sharedPrior with{Phase="shared-wheel-open",Glass=sharedOpen};
        check(ValidateShared("shared-wheel-open",h,sharedOpen,shared,sharedPrior).Length==0,"shared wheel expands same channel and composition");
        check(ValidateShared("shared-wheel-closed",h,sharedGlass,shared,sharedOpenPrior).Length==0,"shared wheel collapses same channel and composition");
        check(ValidateShared("shared-wheel-open",h,sharedOpen,shared with{Demand=shared.Demand with{Generation=8},Presented=8},sharedPrior).Length>0,"shared wheel rejects channel replacement");
        check(ValidateShared("shared-wheel-open",h,sharedOpen with{Generation=2},shared,sharedPrior).Length>0,"shared wheel rejects composition replacement");
        var releasedGlass=new GlassEvidence(new(0,false,false),true,null,false,false,false,false);
        var released=new SharedEvidence(new(0,0,false,false,false),0,0);
        check(ValidateShared("shared-post",null,releasedGlass,released,sharedPrior).Length==0,"shared post permits native reacquisition");
        check(ValidateShared("shared-post",null,releasedGlass,shared with{Demand=shared.Demand with{Live=false,LocalCapture=false}},sharedPrior).Length>0,"shared post refuses quarantined demand");
    }
}