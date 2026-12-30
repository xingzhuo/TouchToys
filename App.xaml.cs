using System;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using TouchAssistant.Models;
using TouchAssistant.Native;
using TouchAssistant.Services;
using TouchAssistant.UI;
using IsolatedUiKind=TouchAssistant.Core.NativeUiAcceptanceKind;

namespace TouchAssistant;

public partial class App : Application
{
    internal static App CurrentApp => (App)Current;
    private readonly Lazy<Mutex> legacyInstance = new(()=>new Mutex(false, Array.Exists(Environment.GetCommandLineArgs(), x => x == "--manual") ? "Local\\TouchAssistant.Manual" : Array.Exists(Environment.GetCommandLineArgs(), x => x == "--smoke-test") ? (Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--resource-baseline")?"Local\\TouchAssistant.ResourceBaseline":"Local\\TouchAssistant.SmokeTest") : "Local\\TouchAssistant.3B00E537", out bool _));
    private Mutex? supervisedInstance;
    private bool instanceOwned;
    private bool startupAdmissionReleased;
    private bool retryFromStartupSettings;
    private string? lastRecoveryFailure;
    private OriginalHostLifecycle? supervisedHost;
    private bool ordinaryBootHost,residentHandoffAllowed,residentHandoffPreparing,residentHandoffAttempted,residentHandoff,residentExitPending;
    private bool? lastLiveTabletPause;
    private Mutex instance=>supervisedInstance??legacyInstance.Value;
    private System.Threading.EventWaitHandle? edgeInputOwner;
    private SettingsStore store = null!;
    private FloatingBall ball = null!;
    private PhysicalKeyService? physicalKeys;
    internal TabletButtonService? TabletButtons {get;private set;}
    private PhysicalDeviceService? physicalDevices;
    internal object? GamepadNavigationContext=>ball?.IsWheelOpen==true?ball:center?.IsOpen==true?center:switcher?.IsOpen==true?switcher:overview?.IsOpen==true?overview:null;
    internal void CancelGamepadCenterInput()=>ball?.CancelGamepadCenterInput();
    internal void NavigateGamepad(int direction,uint pressed,bool move,uint triggers,uint held){if(ball?.IsWheelOpen==true)ball.NavigateGamepad(direction,pressed,held);else if(center?.IsOpen==true)center.NavigateGamepad(direction,pressed,move,triggers);else if(switcher?.IsOpen==true)switcher.NavigateGamepad(direction,pressed,move,triggers);else if(overview?.IsOpen==true)overview.NavigateGamepad(direction,pressed,move,triggers);}
    internal IDisposable? RecordPhysicalKeyboard(Action<int> callback)=>physicalKeys?.Record(key=>DispatchHost(()=>callback(key)));
    internal IDisposable? RecordPhysicalGamepad(Action<uint> callback)=>physicalDevices?.RecordGamepad(callback);
    internal string PhysicalPenStatus=>Services.Localization.T(physicalDevices?.PenStatus??"笔尾事件不可用")+(string.IsNullOrEmpty(PhysicalKeyService.GlobalPenStatus)?"":" · "+Services.Localization.T(PhysicalKeyService.GlobalPenStatus));
    internal void TriggerGlobalPen(string gesture,string source="Hotkey")=>physicalDevices?.GlobalPenEvent(gesture,source);
    private SystemControl system = new();
    private SettingsWindow? settings;
    private ControlCenterWindow? center;
    private Window? trayWindow;
    private TrayIcon? tray;
    private EdgeGesture? edgeGesture;
    private TaskbarMode? taskbarMode;
    private SystemEdgePolicy? edgePolicy;
    private CaptionTouchGuard? captionGuard;
    private ShortcutArk? ark;
    private AccentTheme? accentTheme;
    private bool lastBallEnabled=true,lastArkEnabled;
    private CenterHint? statusHint;
    private bool controlCenterSource;
    internal T FromControlCenter<T>(Func<T> action){bool prior=controlCenterSource;controlCenterSource=true;try{return action();}finally{controlCenterSource=prior;}}
    internal void FromControlCenter(Action action)=>FromControlCenter(()=>{action();return true;});
    private void StatusHint(string text){if(isSmokeTest||exiting)return;statusHint??=new CenterHint();statusHint.Show(new GestureAction{Label=Localization.T(text),Icon=!controlCenterSource?"":text.StartsWith("虚拟 Dial")?"\uE958":text.StartsWith("快捷方舟")?"\uECA5":text.StartsWith("触控圆点")?"\uEA3A":""},ball.Center,1.5);}
    private StageSwitcherWindow? switcher, overview;
    private readonly System.Collections.Generic.List<nint> switchOrder = new();
    private QrScannerWindow? scanner;
    private SystemStatusBadge? statusBadge;
    private DispatcherQueue queue = null!;
    private Task? systemInitialization;
    private readonly Core.ActionDispatchLifetime actionWork=new();
    private bool DispatchHostAsync(Func<Task> action,bool inline=false)=>actionWork.TryDispatch(inline&&queue.HasThreadAccess?null:callback=>queue.TryEnqueue(()=>callback()),action,error=>Diagnostics.Error(error,"OriginalHost.ActionDispatch"));
    private bool DispatchHost(Action action,bool inline=false)=>DispatchHostAsync(()=>{action();return Task.CompletedTask;},inline);
    private bool exiting, openingCenter, isSmokeTest, manualTestMode;
    private InstallerExitSignal? installerExitSignal;
    private EdgeKind? activeEdge;
    private bool settingsActive, scannerActive,reopeningSettings;
    internal string TouchGestureStatus=>edgeGesture?.PassiveTouchStatus??"全局触摸手势未启用";
    internal string DiagnosticStatus=>$"Touch={TouchGestureStatus}; ControlCenter={center?.IsOpen==true}; Stage={switcher?.IsOpen==true}; Overview={overview?.IsOpen==true}; Dial={dial?.IsVisible==true}; MediaPlaying={system.IsPlaying}; WifiAvailable={system.HasWifi}; BluetoothAvailable={system.HasBluetooth}; EdgePolicy={SystemEdgePolicy.Status}";
    private SystemInputControl? inputControl;
    internal SystemInputControl InputControl {get{if(inputControl==null){inputControl=new SystemInputControl(store.StorageDirectory);if(!isSmokeTest)inputControl.BindSettings(store);}return inputControl;}}
    internal SystemInputControl.Candidate? KeyboardTarget=>inputControl?.Target;
    private SystemInputControl? touchpadControl;
    internal SystemInputControl TouchpadControl {get{if(touchpadControl==null){touchpadControl=new SystemInputControl(store.StorageDirectory,true);if(!isSmokeTest)touchpadControl.BindSettings(store);}return touchpadControl;}}
    private VirtualDial? dial;
    public App()
    {
        AppDomain.CurrentDomain.UnhandledException+=(_,e)=>{if(e.ExceptionObject is Exception error)Diagnostics.Error(error,"Runtime.Unhandled");};
        TaskScheduler.UnobservedTaskException+=(_,e)=>Diagnostics.Error(e.Exception,"Task.Unobserved");
        UnhandledException += (_, e) => { Log(e.Exception);try{File.AppendAllText(Path.Combine(AppContext.BaseDirectory,"material-crash.log"),e.Exception.ToString()+Environment.NewLine);}catch{} };
        try {
            InitializeComponent();
        }
        catch(Exception error) { Diagnostics.Error(error,"Application.Initialize");throw; }
    }
    [System.Runtime.InteropServices.DllImport("user32.dll",CharSet=System.Runtime.InteropServices.CharSet.Unicode)]
    private static extern int MessageBoxW(nint hwnd,string text,string caption,uint flags);
    private static void ShowNativeSettingsError(Exception error)=>MessageBoxW(0,error.Message,"TouchToys Settings",0x10);
    // Standalone acceptance UI: no legacy instance ownership, tray, hooks,
    // device service, background URL listener, or direct settings writer.
    private Mutex? isolatedUiInstance,isolatedSharedInstance;
#if HYBRID_ACCEPTANCE_ONLY
    private bool isolatedSharedOnly;
#endif
    private NativeOwnerLifetime? isolatedOwner;
    private bool isolatedOwnerExit;
    private NativeSettingsClient IsolatedClient(System.Threading.CancellationToken cancellation=default)=>new(".ManualNativeTest",cancellation,isolatedOwner);
    private void IsolatedOwnerExited(){
        if(isolatedOwnerExit||isolatedOwner?.Exited!=true)return;
        isolatedOwnerExit=true;
        Diagnostics.Event("NativeUiSettings.Owner","Exact native process exited; old settings session cannot reconnect.");
        if(settings is {} window){
            window.Title="TouchToys Native TEST - core disconnected";
            window.NativeOwnerExited(()=>MessageBoxW(Ui.Handle(window),
                "\u539f\u751f\u540e\u53f0\u5df2\u9000\u51fa\uff0c\u672a\u786e\u8ba4\u7684\u4fee\u6539\u65e0\u6cd5\u4fdd\u5b58\u3002\u662f\u5426\u5173\u95ed\u8bbe\u7f6e\u5e76\u653e\u5f03\u672a\u4fdd\u5b58\u7684\u4fee\u6539\uff1f",
                "TouchToys Settings",0x124)==6);
        }else if(center is {} panel)panel.Close();else if(switcher is {} stage)stage.Close();
        else CloseIsolatedNativeSettings();
    }
    internal void ReportNativeUiSaveError(Exception error){
        Diagnostics.Error(error,"NativeUiSettings.Save");
        ShowNativeSettingsError(error);
    }
#if HYBRID_ACCEPTANCE_ONLY
    [System.Runtime.InteropServices.DllImport("user32.dll",SetLastError=true)]
    [return:System.Runtime.InteropServices.MarshalAs(System.Runtime.InteropServices.UnmanagedType.Bool)]
    private static extern bool SetWindowDisplayAffinity(nint hwnd,uint affinity);
    [System.Runtime.InteropServices.DllImport("user32.dll",SetLastError=true)]
    [return:System.Runtime.InteropServices.MarshalAs(System.Runtime.InteropServices.UnmanagedType.Bool)]
    private static extern bool GetWindowDisplayAffinity(nint hwnd,out uint affinity);
    private void ExcludeSharedController(Window controller){
        if(!isolatedSharedOnly)return;
        var hwnd=Ui.Handle(controller);
        if(hwnd==0||!SetWindowDisplayAffinity(hwnd,0x11)||!GetWindowDisplayAffinity(hwnd,out uint affinity)||affinity!=0x11)
            throw new IOException("Shared presentation controller capture exclusion unavailable.");
    }
#endif
    private void OpenIsolatedNativeSettings(IsolatedUiKind kind)
    {
        try{
            // Retain the legacy common sentinel across all shared hosts so
            // settings/center and old exclusive UI cannot join the session.
            using(var join=new Mutex(false,@"Local\TouchToys.WinUI.Shared.Join.v2")){
                bool entered=false;
                try{
                    try{entered=join.WaitOne(1000);}catch(AbandonedMutexException){entered=true;throw new IOException("Unconfirmed UI transition.");}
                    if(!entered)throw new IOException("UI transition busy.");
                    isolatedUiInstance=new Mutex(false,@"Local\TouchToys.WinUI.Settings.Manual.v1",out bool created);
#if HYBRID_ACCEPTANCE_ONLY
                    if(isolatedSharedOnly){
                        if(created){
                            isolatedSharedInstance=new Mutex(false,@"Local\TouchToys.WinUI.Shared.Manual.v2",out bool sharedCreated);
                            if(!sharedCreated)throw new IOException("Incomplete shared UI transition.");
                        }else{
                            if(!Mutex.TryOpenExisting(@"Local\TouchToys.WinUI.Shared.Manual.v2",out isolatedSharedInstance))
                                throw new IOException("Exclusive UI is still open.");
                        }
                    }else
#endif
                    if(!created||Mutex.TryOpenExisting(@"Local\TouchToys.WinUI.Shared.Manual.v2",out isolatedSharedInstance)){
                        throw new IOException("Another isolated UI is still open.");
                    }
                }finally{if(entered)join.ReleaseMutex();}
            }
            Resources["TouchToysIconFontFamily"]=new Microsoft.UI.Xaml.Media.FontFamily(SystemIconFont.Default);
            queue=DispatcherQueue.GetForCurrentThread();
            if(kind is IsolatedUiKind.Settings or IsolatedUiKind.Center or IsolatedUiKind.Stage)isolatedOwner=new NativeOwnerLifetime();
            store=new SettingsStore(IsolatedClient(),isolatedManual:true,readOnlyPresentation:kind!=IsolatedUiKind.Settings&&kind!=IsolatedUiKind.Center);
            UnhandledException+=(_,eventArgs)=>{
                if(eventArgs.Exception is IOException or OperationCanceledException or UnauthorizedAccessException){
                    eventArgs.Handled=true;ReportNativeUiSaveError(eventArgs.Exception);
                }
            };
            Localization.Use(store.Value.Language);
                        accentTheme=new AccentTheme(store);
            if(kind==IsolatedUiKind.Settings)ShowIsolatedSettingsWindow();
            else if(kind==IsolatedUiKind.Center)ShowIsolatedCenterWindow();
            else if(kind==IsolatedUiKind.Stage)ShowIsolatedStageWindow();
#if HYBRID_ACCEPTANCE_ONLY
            else if(kind==IsolatedUiKind.Ball)_=ShowLeasedBallWindowAsync();
            else if(kind==IsolatedUiKind.Dial)_=ShowLeasedDialWindowAsync();
            else if(kind==IsolatedUiKind.Touchpad)_=ShowLeasedPadWindowAsync();
            else if(kind==IsolatedUiKind.Ark)_=ShowLeasedArkWindowAsync();
            else if(kind==IsolatedUiKind.Gamepad)_=ShowLeasedGamepadWindowAsync();
#endif
            else throw new InvalidOperationException("Unsupported isolated UI kind.");
            isolatedOwner?.Arm(()=>queue.TryEnqueue(IsolatedOwnerExited));
        }catch(Exception error){
            Diagnostics.Error(error,"NativeUiSettings.Connect");
            ShowNativeSettingsError(error);
            CloseIsolatedNativeSettings();
        }
    }
#if HYBRID_ACCEPTANCE_ONLY
    // A test controller is not the actual component UI. The original component
    // owns all drawing, animation and hit testing. Keep this common shell only
    // for explicit acceptance sessions, never create a second product UI.
    private void InitializeLeasedController(Window window,string description,Action close,Action closed){

        window.Closed+=(_,_)=>closed();

        var panel=new StackPanel{Spacing=12,Padding=new Thickness(20)};
        panel.Children.Add(new TextBlock{Text=description,TextWrapping=TextWrapping.Wrap});
        var button=new Button{Content="Close preview"};
        button.Click+=(_,_)=>close();panel.Children.Add(button);
        window.Content=panel;

    }
    private static void PlaceLeasedController(Window window,Win32.POINT point){
        var monitor=Win32.Monitor(point).rcMonitor;var scale=Win32.Scale(point);
        window.AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(monitor.Left+monitor.Width/2,
            monitor.Top+monitor.Height/4,(int)(420*scale),(int)(220*scale)));
    }
    private async Task ShowLeasedBallWindowAsync(){
        var lease=new BallPresentationSession();
        Window? controller=null;FloatingBall? preview=null;
        bool closed=false;
        void Close(){
            if(closed)return;closed=true;
            try{preview?.Dispose();}
            finally{
                preview=null;
                try{lease.Dispose();}
                finally{if(controller!=null)controller.Close();else CloseIsolatedNativeSettings();}
            }
        }
        try{
            await lease.AcquireAsync(()=>queue.TryEnqueue(Close),sharedOnly:isolatedSharedOnly);
            if(closed)return;
            if(!lease.Live)throw new IOException("Presentation ownership is unavailable.");
            var grant=lease.Grant;
            controller=new Window{Title="TouchToys Native TEST - Leased ball presentation"};
            InitializeLeasedController(controller,"Native-owned touch presentation. Single/two-finger visual feedback only; no system actions or settings writes.",Close,()=>{
                try{
                    if(!closed){
                        closed=true;
                        try{preview?.Dispose();}finally{preview=null;lease.Dispose();}
                    }
                }finally{CloseIsolatedNativeSettings();}
            });

            ExcludeSharedController(controller);
            var point=new Win32.POINT(grant.X,grant.Y);
            PlaceLeasedController(controller,point);
            preview=new FloatingBall(store,presentationOnly:true,presentationPointer:lease.ForwardPointer,presentationAbort:()=>queue.TryEnqueue(Close));
            preview.PositionAt(point);
            if(!lease.Live){Close();return;}
            bool shared=await preview.TryPrepareSharedGlassAsync(lease);
            if(closed||!lease.Live){Close();return;}
            if(!shared){
                var glassStyle=await lease.ReserveGlassAsync();
                if(closed||!lease.Live){Close();return;}
                if(glassStyle.HasValue)preview.TryPrepareGlass(lease,glassStyle.Value);
            }
            if(closed||!lease.Live){Close();return;}
            _=lease.WatchVisualAsync(state=>{if(!closed)preview?.ApplyPresentationVisual(state);},()=>queue.TryEnqueue(Close));
            preview.SetVisible(true);controller.Activate();
        }catch(Exception error){
            if(closed)return;
            Diagnostics.Error(error,"NativeUiBall.Presentation");
            try{ShowNativeSettingsError(error);}finally{Close();}
        }
    }
    private async Task ShowLeasedDialWindowAsync(){
        var lease=new BallPresentationSession();
        Window? controller=null;VirtualDial? preview=null;bool closed=false;
        void Close(){
            if(closed)return;closed=true;
            try{preview?.Dispose();}finally{preview=null;lease.Dispose();if(controller!=null)controller.Close();else CloseIsolatedNativeSettings();}
        }
        try{
            await lease.AcquireAsync(()=>queue.TryEnqueue(Close),dial:true,sharedOnly:isolatedSharedOnly);
            if(closed)return;
            if(!lease.Live)throw new IOException("Dial presentation ownership unavailable.");
            var grant=lease.DialGrant;
            controller=new Window{Title="TouchToys Native TEST - Leased Dial presentation"};
            InitializeLeasedController(controller,"Original Dial presentation with native-owned touch gestures and tool selection. Visual feedback only; no system actions or settings writes.",Close,()=>{try{if(!closed){closed=true;try{preview?.Dispose();}finally{preview=null;lease.Dispose();}}}finally{CloseIsolatedNativeSettings();}});

            ExcludeSharedController(controller);
            var point=new Win32.POINT(grant.X,grant.Y);
            PlaceLeasedController(controller,point);
            preview=new VirtualDial(store,presentationOnly:true,presentationPointer:lease.ForwardPointer,presentationAbort:()=>queue.TryEnqueue(Close));preview.PositionAt(point);preview.SelectedTool=grant.Tool;
            if(!lease.Live){Close();return;}
            bool shared=await preview.TryPrepareSharedGlassAsync(lease);
            if(closed||!lease.Live){Close();return;}
            if(!shared){var glassStyle=await lease.ReserveGlassAsync();if(closed||!lease.Live){Close();return;}if(glassStyle.HasValue)preview.PrepareGlass(lease,glassStyle.Value);}
            preview.Toggle();
            _=lease.WatchDialVisualAsync(state=>{if(!closed)preview?.ApplyPresentationVisual(state);},()=>queue.TryEnqueue(Close));
            controller.Activate();
        }catch(Exception error){
            if(closed)return;Diagnostics.Error(error,"NativeUiDial.Presentation");
            try{ShowNativeSettingsError(error);}finally{Close();}
        }
    }
    private async Task ShowLeasedPadWindowAsync(){
        var lease=new BallPresentationSession();
        Window? controller=null;VirtualTouchpad? preview=null;bool closed=false;
        void Close(){
            if(closed)return;closed=true;
            try{preview?.Dispose();}finally{preview=null;lease.Dispose();if(controller!=null)controller.Close();else CloseIsolatedNativeSettings();}
        }
        try{
            await lease.AcquireAsync(()=>queue.TryEnqueue(Close),pad:true,sharedOnly:isolatedSharedOnly);
            if(closed)return;
            if(!lease.Live)throw new IOException("Pad presentation ownership unavailable.");
            var grant=lease.PadGrant;
            controller=new Window{Title="TouchToys Native TEST - Leased Pad presentation"};
            InitializeLeasedController(controller,"Original touchpad, native-owned independent contacts and geometry. Visual feedback only; no cursor output or settings writes.",Close,()=>{try{if(!closed){closed=true;try{preview?.Dispose();}finally{preview=null;lease.Dispose();}}}finally{CloseIsolatedNativeSettings();}});

            ExcludeSharedController(controller);
            var point=new Win32.POINT(grant.Geometry.X,grant.Geometry.Y);
            PlaceLeasedController(controller,point);
            preview=new VirtualTouchpad(store,presentationOnly:true,presentationPointer:lease.ForwardRawPointer,presentationAbort:()=>queue.TryEnqueue(Close));
            if(!lease.Live){Close();return;}
            bool shared=await preview.TryPrepareSharedGlassAsync(lease);
            if(closed||!lease.Live){Close();return;}
            if(!shared){var glassStyle=await lease.ReserveGlassAsync();if(closed||!lease.Live){Close();return;}if(glassStyle.HasValue)preview.PrepareGlass(lease,glassStyle.Value);}
            _=lease.WatchPadVisualAsync(state=>{if(!closed)preview?.ApplyPresentationVisual(state);},()=>queue.TryEnqueue(Close));
            controller.Activate();
        }catch(Exception error){
            if(closed)return;Diagnostics.Error(error,"NativeUiPad.Presentation");
            try{ShowNativeSettingsError(error);}finally{Close();}
        }
    }
    private async Task ShowLeasedArkWindowAsync(){
        var lease=new BallPresentationSession();
        Window? controller=null;ShortcutArk? preview=null;bool closed=false;
        void Close(){
            if(closed)return;closed=true;
            try{preview?.Dispose();}finally{preview=null;lease.Dispose();if(controller!=null)controller.Close();else CloseIsolatedNativeSettings();}
        }
        try{
            await lease.AcquireAsync(()=>queue.TryEnqueue(Close),ark:true,sharedOnly:isolatedSharedOnly);
            if(closed)return;
            if(!lease.Live)throw new IOException("Ark presentation ownership unavailable.");
            var grant=lease.ArkGrant;
            controller=new Window{Title="TouchToys Native TEST - Leased Ark presentation"};
            InitializeLeasedController(controller,"Original Ark with native-owned bubble slots, pinning and visual held state. No system actions or settings writes.",Close,()=>{try{if(!closed){closed=true;try{preview?.Dispose();}finally{preview=null;lease.Dispose();}}}finally{CloseIsolatedNativeSettings();}});

            ExcludeSharedController(controller);
            var point=new Win32.POINT(grant.Header.X,grant.Header.Y);
            PlaceLeasedController(controller,point);
            preview=new ShortcutArk(store,presentationOnly:true,presentationPointer:lease.ForwardArkPointer,presentationAbort:()=>queue.TryEnqueue(Close));
            if(!lease.Live){Close();return;}
            bool shared=await preview.TryPrepareSharedGlassAsync(lease);
            if(closed||!lease.Live){Close();return;}
            if(!shared){var glassStyle=await lease.ReserveGlassAsync();if(closed||!lease.Live){Close();return;}if(glassStyle.HasValue)preview.PrepareGlass(lease,glassStyle.Value);}
            _=lease.WatchArkVisualAsync(state=>{if(!closed)preview?.ApplyPresentationVisual(state);},()=>queue.TryEnqueue(Close));
            controller.Activate();
        }catch(Exception error){
            if(closed)return;Diagnostics.Error(error,"NativeUiArk.Presentation");
            try{ShowNativeSettingsError(error);}finally{Close();}
        }
    }
    private async Task ShowLeasedGamepadWindowAsync(){
        var lease=new BallPresentationSession();
        Window? controller=null;VirtualGamepad? preview=null;OriginalGlassBridge? sharedBridge=null;bool closed=false;
        void Close(){
            if(closed)return;closed=true;
            try{preview?.Dispose();}finally{preview=null;try{sharedBridge?.Close();}finally{sharedBridge=null;lease.Dispose();if(controller!=null)controller.Close();else CloseIsolatedNativeSettings();}}
        }
        try{
            await lease.AcquireAsync(()=>queue.TryEnqueue(Close),gamepad:true,sharedOnly:isolatedSharedOnly);
            if(closed)return;
            if(!lease.Live)throw new IOException("Gamepad presentation ownership unavailable.");
            controller=new Window{Title="TouchToys Native TEST - Leased Gamepad presentation"};
            InitializeLeasedController(controller,"Original gamepad with native-owned control slots and visual states. Global layouts, selector and enabled shields; no system input output or settings writes.",Close,()=>{try{if(!closed){closed=true;try{preview?.Dispose();}finally{preview=null;try{sharedBridge?.Close();}finally{sharedBridge=null;lease.Dispose();}}}}finally{CloseIsolatedNativeSettings();}});

            ExcludeSharedController(controller);
            Win32.GetCursorPos(out var point);var monitor=Win32.Monitor(point).rcWork;var scale=Win32.Scale(point);
            var shieldRects=Array.Empty<GamepadPresentationLayout.Rect>();
            void PlaceController(){
                shieldRects=lease.GamepadInventory.Nodes.Where(n=>n.Key.Role==GamepadPresentationNodeRole.Shield)
                    .Select(n=>new GamepadPresentationLayout.Rect(n.X,n.Y,n.Width,n.Height)).ToArray();
                var rect=GamepadPresentationLayout.ControllerRect(new(monitor.Left,monitor.Top,monitor.Width,monitor.Height),(int)(420*scale),(int)(220*scale),shieldRects)
                    ??throw new IOException("No safe location for the Gamepad close controller.");
                controller.AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(rect.X,rect.Y,rect.Width,rect.Height));
            }
            PlaceController();
            bool ControllerSafe()=>controller!=null&&Win32.GetWindowRect(Ui.Handle(controller),out var actualController)&&
                actualController.Width>0&&actualController.Height>0&&
                !shieldRects.Any(r=>r.Intersects(new(actualController.Left,actualController.Top,actualController.Width,actualController.Height)));
            if(!ControllerSafe())throw new IOException("Gamepad controller overlaps a shield.");
            controller.AppWindow.Changed+=(_,args)=>{
                if(!closed&&(args.DidPositionChange||args.DidSizeChange)&&!ControllerSafe())queue.TryEnqueue(Close);
            };
            void ReleaseWindows(){
                if(closed||preview==null||!preview.PresentationContactsIdle)throw new IOException("Gamepad preview has not confirmed all physical contacts released.");
                if(sharedBridge!=null?!preview.SuspendSharedForLayout(lease.GamepadGeneration):!preview.CloseGlassForLayout())throw new IOException("Gamepad renderer release unconfirmed.");
                preview.Dispose();preview=null;
            }
            void BuildWindows(){
                if(closed||preview!=null||!lease.Live)throw new IOException("Gamepad preview unavailable.");
                PlaceController();
                if(!ControllerSafe())throw new IOException("Gamepad controller overlaps a shield.");
                var inventory=lease.GamepadInventory;
                var header=new NativeSettingsClient.GamepadHeader(inventory.Header.Layout,inventory.Nodes.Count(n=>n.Key.Role==GamepadPresentationNodeRole.Control));
                preview=new VirtualGamepad(store,presentationOnly:true,presentationHeader:header,presentationPointer:lease.ForwardGamepadPointer,presentationAbort:()=>queue.TryEnqueue(Close),presentationInventory:inventory,presentationLive:()=>lease.Live,presentationGeneration:lease.GamepadGeneration);
            }
            void PrepareWindows(NativeSettingsClient.GamepadVisual state){
                if(closed||preview==null)throw new IOException("Gamepad preview closed.");preview.PreparePresentationVisual(state);
            }
            async Task PrepareGlass(){
                if(closed||preview==null||!lease.Live)throw new IOException("Gamepad preview closed before glass preparation.");
                bool shared=await preview.TryPrepareSharedGlassAsync(lease,sharedBridge,
                    ()=>new OriginalGlassBridge(queue,()=>lease.Live,()=>queue.TryEnqueue(Close),()=>preview?.SharedFirstPresented()),
                    bridge=>sharedBridge=bridge);
                if(closed||preview==null||!lease.Live)throw new IOException("Gamepad preview closed during glass preparation.");
                if(!shared){
                    if(sharedBridge!=null)throw new IOException("Accepted shared channel cannot fall back.");
                    var style=await lease.ReserveGlassAsync();
                    if(closed||preview==null||!lease.Live)throw new IOException("Gamepad preview closed during reservation.");
                    if(style.HasValue)preview.PrepareGlass(lease,style.Value);
                }
            }
            BuildWindows();
            if(!lease.Live){Close();return;}
            await lease.PrepareGamepadWindowsAsync(PrepareWindows,PrepareGlass);
            if(closed||!lease.Live){Close();return;}
            controller.Activate();
            if(!ControllerSafe()){Close();return;}
            _=lease.WatchGamepadVisualAsync(state=>{if(!closed){if(ControllerSafe())preview?.ApplyPresentationVisual(state);else Close();}},()=>queue.TryEnqueue(Close),ReleaseWindows,BuildWindows,PrepareWindows,PrepareGlass,pressed=>{if(!closed)preview?.ApplyPresentationSelector(pressed);});
        }catch(Exception error){
            if(closed)return;Diagnostics.Error(error,"NativeUiGamepad.Presentation");
            try{ShowNativeSettingsError(error);}finally{Close();}
        }
    }
#endif
    private void ShowIsolatedCenterWindow(){
        if(isolatedOwnerExit||Core.RegisteredOneShot.RetirementFault){CloseIsolatedNativeSettings();return;}
        bool closeReady=false;
        var transition=new CenterNavigationTransition();
        var destination=CenterDestination.Exit;
        Action<string?>? navigateToSettings=null;
        HybridNavigationSurface? navigation=null;
        Func<bool,bool>? requestDial=null;
        var runtime=new IsolatedControlCenterBackend(message=>Diagnostics.Event("NativeUiCenter",message),
            feature=>navigateToSettings?.Invoke(feature),visible=>requestDial?.Invoke(visible)==true,isolatedOwner);
        var window=new ControlCenterWindow(store,system,runtime);
        navigateToSettings=feature=>{
            if(transition.Request(CenterDestination.Settings,feature)){
                Diagnostics.Event("NativeUiCenter.Navigation","Settings intent accepted.");
                _=CloseCenterAsync();
            }
        };
        center=window;window.Title="TouchToys Native TEST - WinUI center";
        window.Closed+=(_,_)=>{
            center=null;system.Dispose();
            if(destination==CenterDestination.Exit){CloseIsolatedNativeSettings();return;}
            // Keep the same exclusive UI-host mutex; read the current native
            // revision again instead of carrying a potentially stale model.
            if(!queue.TryEnqueue(()=>{
                try{
                    if(isolatedOwnerExit||Core.RegisteredOneShot.RetirementFault){CloseIsolatedNativeSettings();return;}
                    accentTheme?.Dispose();accentTheme=null;store.Dispose();
                    store=new SettingsStore(IsolatedClient(),isolatedManual:true);
                    Localization.Use(store.Value.Language);accentTheme=new AccentTheme(store);
                    if(destination==CenterDestination.Settings)ShowIsolatedSettingsWindow(transition.Feature);
                    else{system=new SystemControl();ShowIsolatedCenterWindow();}
                }catch(Exception error){ReportNativeUiSaveError(error);CloseIsolatedNativeSettings();}
            }))CloseIsolatedNativeSettings();
        };
        async Task CloseCenterAsync(){
            if(!ReferenceEquals(center,window)||!transition.BeginClose())return;
            if(transition.Destination==CenterDestination.Dial)Diagnostics.Event("NativeUiCenter.DialHandoff","Reserved Dial intent; starting center hide/release.");
            if(window.IsOpen)window.HideForSwitch();
            try{
                var released=await runtime.ReleaseMediaOnCloseAsync();
                if(transition.Destination==CenterDestination.Dial)Diagnostics.Event("NativeUiCenter.DialHandoff","Center release confirmed="+released);
                destination=transition.Complete(released&&!Core.RegisteredOneShot.RetirementFault);
                Diagnostics.Event("NativeUiCenter.Navigation","Center release confirmed="+released+"; destination="+destination);
                if(!released)Diagnostics.Event("NativeUiCenter","Center release not confirmed; host will exit.");
                if(destination==CenterDestination.Dial){
                    destination=CenterDestination.Exit;
                    try{
                        if(navigation==null||window.IsOpen||Win32.IsWindowVisible(Ui.Handle(window))||!transition.DialVisible.HasValue)
                            throw new IOException("Center hidden state not confirmed; Dial request cancelled.");
                        using var budget=new System.Threading.CancellationTokenSource(TimeSpan.FromSeconds(2));
                        var client=IsolatedClient(budget.Token);
                        var desired=transition.DialVisible.Value;
                        if(!await client.QueueCenterDialAsync(desired,navigation.VerifyOwner))throw new IOException("Native Dial exit handoff was rejected.");
                        Diagnostics.Event("NativeUiCenter","Dial intent queued for confirmed center exit (not visibility): "+desired);
                    }catch(Exception error){Diagnostics.Error(error,"NativeUiCenter.DialHandoff");}
                }
            }finally{
                closeReady=true;
                if(ReferenceEquals(center,window)){Ui.ReleaseTitleBar(window);window.Close();}
            }
        }
        requestDial=visible=>{
            if(!transition.RequestDial(visible))return false;
            _=CloseCenterAsync();return true;
        };
        window.AppWindow.Closing+=(sender,args)=>{if(!closeReady){args.Cancel=true;queue.TryEnqueue(()=>_=CloseCenterAsync());}};
        window.Dismissed+=()=>queue.TryEnqueue(()=>_=CloseCenterAsync());
        navigation=new HybridNavigationSurface(window,isolatedOwner!,wantsSettings=>{
            if(transition.Sealed||!ReferenceEquals(center,window))return false;
            if(!wantsSettings&&!transition.Closing&&window.IsOpen&&transition.Destination==CenterDestination.Exit)
                return queue.TryEnqueue(()=>{if(!transition.Closing&&window.IsOpen)window.Activate();});
            // Reserve the requested destination before acknowledging the native
            // message. Dismissed cannot overwrite this request with Exit.
            if(!transition.Request(wantsSettings?CenterDestination.Settings:CenterDestination.Center))return false;
            if(transition.Closing)return true;
            return queue.TryEnqueue(()=>_=CloseCenterAsync());
        });
        Win32.GetCursorPos(out var p);window.ShowPanel(p);
    }
    private void ShowIsolatedStageWindow(){
        if(isolatedOwnerExit||isolatedOwner?.IsLive!=true||!InputDesktopState.CanInteract())
            throw new IOException("Original Stage owner or desktop is unavailable.");
        var window=new StageSwitcherWindow(false,store,readOnlyAcceptance:true);
        switcher=window;window.Title="TouchToys Native TEST - WinUI stage";
        bool closed=false;
        window.Closed+=(_,_)=>{
            closed=true;switcher=null;CloseIsolatedNativeSettings();
        };
        window.Dismissed+=()=>queue.TryEnqueue(()=>{if(!closed&&ReferenceEquals(switcher,window))window.Close();});
        try{
            Win32.GetCursorPos(out var p);
            window.Show(p,false,EdgeKind.Left);
        }catch{if(!closed)window.Close();throw;}
    }
    private bool isolatedReopening;
    private void ShowIsolatedSettingsWindow(string? feature=null){
        if(isolatedOwnerExit||Core.RegisteredOneShot.RetirementFault){CloseIsolatedNativeSettings();return;}
        var runtime=new IsolatedSettingsBackend((refresh,destination)=>{
            if(settings==null||isolatedOwnerExit)return;isolatedReopening=true;
            try{
                settings.Close();
                if(settings!=null)return;
                if(isolatedOwnerExit||Core.RegisteredOneShot.RetirementFault){CloseIsolatedNativeSettings();return;}
                if(refresh){
                    // Rebuild original pages against a fresh native revision.
                    accentTheme?.Dispose();accentTheme=null;store.Dispose();
                    store=new SettingsStore(IsolatedClient(),isolatedManual:true);
                    Localization.Use(store.Value.Language);accentTheme=new AccentTheme(store);
                }
                if(!queue.TryEnqueue(()=>ShowIsolatedSettingsWindow(destination??feature)))
                    CloseIsolatedNativeSettings();
            }catch(Exception error){
                ReportNativeUiSaveError(error);
                if(settings==null)CloseIsolatedNativeSettings();
            }finally{isolatedReopening=false;}
        },message=>{if(!isolatedOwnerExit&&isolatedOwner?.Exited!=true)ShowNativeSettingsError(new InvalidOperationException(message));},isolatedOwner!);
        var window=new SettingsWindow(store,()=>{},()=>settings?.Close(),runtime);
        settings=window;
        window.Title="TouchToys Native TEST - WinUI settings";
        window.Closed+=(_,_)=>{settings=null;if(!isolatedReopening)CloseIsolatedNativeSettings();};
        bool switching=false;
        _=new HybridNavigationSurface(window,isolatedOwner!,wantsSettings=>{
            if(switching||!ReferenceEquals(settings,window))return false;
            return queue.TryEnqueue(()=>{
                if(switching||!ReferenceEquals(settings,window))return;
                if(wantsSettings){window.Activate();return;}
                switching=true;isolatedReopening=true;
                try{
                    window.Close(); // original PrepareClose flushes pending saves; may reject
                    if(settings!=null)return;
                    if(isolatedOwnerExit||Core.RegisteredOneShot.RetirementFault){CloseIsolatedNativeSettings();return;}
                    accentTheme?.Dispose();accentTheme=null;store.Dispose();
                    store=new SettingsStore(IsolatedClient(),isolatedManual:true);
                    Localization.Use(store.Value.Language);accentTheme=new AccentTheme(store);
                    system.Dispose();system=new SystemControl();
                    ShowIsolatedCenterWindow();
                }catch(Exception error){
                    ReportNativeUiSaveError(error);
                    if(settings==null)CloseIsolatedNativeSettings();
                }finally{switching=false;isolatedReopening=false;}
            });
        });
        window.Activate();if(feature!=null)window.ShowFeature(feature);
    }
    private bool isolatedExitClosing;
    private void CloseIsolatedNativeSettings(){
        if(isolatedExitClosing)return;isolatedExitClosing=true;
        isolatedOwner?.Dispose();isolatedOwner=null;
        if(Core.RegisteredOneShot.RetirementFault){Environment.ExitCode=2;Diagnostics.Event("NativeUi.Exit","Registered wait or scope retirement unconfirmed; process-exit cleanup required.");}
        accentTheme?.Dispose();accentTheme=null;
        settings=null;
        store?.Dispose();
        // An unconfirmed scope must retain the admission guard until process exit.
        if(!Core.RegisteredOneShot.RetirementFault){
            isolatedSharedInstance?.Dispose();isolatedSharedInstance=null;
            isolatedUiInstance?.Dispose();isolatedUiInstance=null;
            if(legacyInstance.IsValueCreated)instance.Dispose();
        }
        Exit();
    }
#if HYBRID_ACCEPTANCE_ONLY
    // Real WinUI dispatcher and real registered waits, with no input hooks,
    // no resident mutex, no production settings and no external side effects.
    private void RunIsolatedSupervisorLifecycle(OriginalHostLifecycle lifecycle){
        var queue=Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread();
        bool stopping=false;
        void Stop(){
            if(stopping)return;
            stopping=true;
            var evidence=new Core.HostExitEvidence("WaitRetirement");
            evidence.Record("WaitRetirement",lifecycle.StopForHostExit());
            Environment.ExitCode=lifecycle.Acknowledge(evidence)?0:4;
            Exit();
        }
        if(!lifecycle.Arm(queue,Stop)||!lifecycle.SignalReady()){Stop();return;}
        // Exit request is intent; only the Core stop can permit Clean ACK.
        if(!queue.TryEnqueue(()=>{if(!lifecycle.RequestExit())Stop();}))Stop();
    }
#endif
    private readonly long hostConstructionTick=Environment.TickCount64;
    protected override async void OnLaunched(LaunchActivatedEventArgs args)
    {
#if DEBUG
        var captureArgs=Environment.GetCommandLineArgs().Skip(1).ToArray();
        if(captureArgs.Length==2&&captureArgs.Contains("--smoke-test")&&captureArgs.Contains("--launcher-capture-policy-check")){
            try{PanelDrag.CheckLauncherCapturePolicy();File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"launcher-capture-policy-check.txt"),"PASS: actual WinUI GridViewItem/SelectorItem, ListViewItem, interactive controls and blank chrome.");}
            catch(Exception error){File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"launcher-capture-policy-check.txt"),error.ToString());Environment.ExitCode=1;}
            Exit();return;
        }
        if(captureArgs.Length==2&&captureArgs.Contains("--smoke-test")&&captureArgs.Contains("--startup-switch-policy-check")){
            try{await StartupToggleBinding.CheckAsync();File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"startup-switch-policy-check.txt"),"PASS: WinUI startup switch pending state, successful readback, denied policy rollback and disabled backend; no OS registration changed.");}
            catch(Exception error){File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"startup-switch-policy-check.txt"),error.ToString());Environment.ExitCode=1;}
            Exit();return;
        }
#endif
        Diagnostics.Event("Application","OnLaunched");
#if SUPERVISOR_FUNCTIONAL_TEST
        if(!OriginalHostLifecycle.ConfirmFunctionalTestIdentity()){
            Diagnostics.State("OriginalHost.FunctionalTestIdentity","Launch blocked: this test binary is not running from its authorized package identity or protected Program Files path.");
            MessageBoxW(0,"TouchToys 测试版本身份验证失败。请从‘TouchToys（功能测试）’开始菜单入口启动，并确认程序安装在受保护的 Program Files 目录中。","TouchToys",0x30);
            Environment.ExitCode=2;Exit();return;
        }
#endif
        var hostArgs=Environment.GetCommandLineArgs().Skip(1).ToArray();
        // Collect timestamps in memory, not one synchronous disk write per stage.
        // The Core trace uses its own monotonic clock and records the child PID.
        var startupStages=hostArgs.Contains("--smoke-test")?null:new System.Collections.Generic.List<string>(24);
        void MarkStartup(string stage){
            if(startupStages!=null)startupStages.Add(stage+"="+(Environment.TickCount64-hostConstructionTick));
        }
        MarkStartup("launched");
#if DEBUG
        if(hostArgs.Contains("--smoke-test")&&hostArgs.Contains("--startup-memory-trace"))startupMemoryRows=new();
        StartupMemorySample("framework launched");
#endif
#if DEBUG
        if(hostArgs.Contains("--smoke-test")&&hostArgs.Contains("--settings-utf8-load-check")){
            SettingsUtf8LoadCheck();return;
        }
        if(hostArgs.Contains("--smoke-test")&&hostArgs.Contains("--startup-resource-check")){
            _=StartupResourceCheckAsync();return;
        }
        if(hostArgs.Contains("--smoke-test")&&hostArgs.Contains("--active-memory-minimal")){
            _=MinimalMemoryCheckAsync();return;
        }
#endif
        if(hostArgs.Contains("--manual-core-standby",StringComparer.OrdinalIgnoreCase)){
#if ORIGINAL_HOST_ROUTING
            Environment.ExitCode=hostArgs.Length==1&&hostArgs[0]=="--manual-core-standby"&&
                OriginalHostLifecycle.ActivateOrdinary(3)==OriginalHostLifecycle.ActivationResult.LaunchRequested?0:4;
#else
            Environment.ExitCode=4;
#endif
            Exit();return;
        }
        bool detachedResident=false,manualWake=false,detachedSettings=false,recoveryResident=false;
        DispatcherQueue? detachedDispatcher=null;
        if(hostArgs.Contains(Core.OriginalHostArguments.DetachedFlag,StringComparer.OrdinalIgnoreCase)){
#if HYBRID_ACCEPTANCE_ONLY
            Environment.ExitCode=2;Exit();return;
#else
            detachedDispatcher=DispatcherQueue.GetForCurrentThread();
            if(detachedDispatcher==null||!OriginalHostLifecycle.AuthorizeDetached(hostArgs,out detachedSettings,out manualWake)){
                Diagnostics.State("OriginalHost.DetachedActivation","Handoff cancelled or not admitted before input startup.");
                Environment.ExitCode=4;Exit();return;
            }
            detachedResident=true;
#endif
        }
        if(hostArgs.Contains(Core.OriginalHostArguments.Flag,StringComparer.OrdinalIgnoreCase)){
#if HYBRID_ACCEPTANCE_ONLY
            // This package can never fall through to production settings or input.
            supervisedHost=OriginalHostLifecycle.AuthorizeAcceptance(hostArgs);
            if(supervisedHost==null){Environment.ExitCode=2;Exit();return;}
            RunIsolatedSupervisorLifecycle(supervisedHost);
            return;
#else
            supervisedHost=OriginalHostLifecycle.Authorize(hostArgs);
            if(supervisedHost==null){Environment.ExitCode=2;Exit();return;}
#endif
        }
#if HYBRID_ACCEPTANCE_ONLY
        // Separate NativeAcceptance package: never fall through to resident.
        if(hostArgs.Length==0&&!string.IsNullOrWhiteSpace(args.Arguments))hostArgs=new[]{args.Arguments.Trim()};
        var isolatedKind=Core.OriginalHostArguments.NativeUiAcceptance(hostArgs,true,out isolatedSharedOnly);
#else
        // Do not convert an unknown/reserved packaged activation into a
        // default resident startup or expand the legacy CLI acceptance path.
        if(hostArgs.Length==0&&(args.Arguments??"").Trim().StartsWith(Core.OriginalHostArguments.NativeUiPrefix,StringComparison.OrdinalIgnoreCase)){
            Exit();return;
        }
        var isolatedKind=Core.OriginalHostArguments.NativeUiAcceptance(hostArgs,false,out _);
#endif
        if(isolatedKind==IsolatedUiKind.Rejected){Exit();return;}
        if(isolatedKind!=IsolatedUiKind.None){OpenIsolatedNativeSettings(isolatedKind);return;}
        if(Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--diagnose"||x=="--restore")){
            _=NativeDiagnosticCommand();return;
        }
        string? startupUri=AppUrlBridge.GetUriArgument(Environment.GetCommandLineArgs());
        if(hostArgs.Length==0&&string.Equals(args.Arguments?.Trim(),Core.OriginalHostArguments.StartupBrokerReentryFlag,StringComparison.Ordinal))
            hostArgs=new[]{Core.OriginalHostArguments.StartupBrokerReentryFlag};
        bool windowsStartupTask=false;
        bool startupActivation=Core.OriginalHostArguments.IsStartup(hostArgs);
        try{
            var activation=Microsoft.Windows.AppLifecycle.AppInstance.GetCurrent().GetActivatedEventArgs();
            windowsStartupTask=activation.Kind==Microsoft.Windows.AppLifecycle.ExtendedActivationKind.StartupTask;
            startupActivation|=windowsStartupTask;
            if(activation.Kind==Microsoft.Windows.AppLifecycle.ExtendedActivationKind.Protocol&&activation.Data is Windows.ApplicationModel.Activation.ProtocolActivatedEventArgs protocol)startupUri=protocol.Uri.AbsoluteUri;
        }catch(Exception error){Diagnostics.Error(error,"AppUrlBridge.Activation");}
        if(Core.OriginalHostArguments.IsSettingsOnly(hostArgs,startupActivation)){
            ShowStartupWithoutInput("Settings-only activation after input startup could not complete.",true);
            return;
        }
        bool nativeV2 = Array.IndexOf(Environment.GetCommandLineArgs(), "--native-settings-v2") >= 0;
        bool nativeSettings = nativeV2 || Array.IndexOf(Environment.GetCommandLineArgs(), "--native-settings") >= 0;
        if (nativeSettings) startupUri = "touchtoys://native-settings";
        bool approvedResidentRoute=false,coreFallbackRoute=false;
        bool plainInteractive=Core.OriginalHostArguments.PlainInteractiveLaunch(hostArgs,startupUri,args.Arguments,startupActivation);
        bool openWhenNotReady=!detachedResident&&supervisedHost==null&&!nativeSettings&&
            Core.OriginalHostArguments.CanShowStartupAvailability(hostArgs,startupUri,args.Arguments,startupActivation);
        void StartWithAvailableFeatures(string reason) => ShowStartupWithoutInput(reason,openWhenNotReady);
        bool earlyInstanceOwned=false,residentReclaimAttempted=false,residentReclaimed=false,residentForwardedDuringReclaim=false;
        bool OrdinaryReclaimAllowed()=>StartupResidentReclaim.CanAttempt(hostArgs,startupUri,args.Arguments,openWhenNotReady||plainInteractive,
                detachedResident||supervisedHost!=null||nativeSettings||coreFallbackRoute)&&
                !DesktopVisibility.Locked&&InputDesktopState.CanInteract();
        bool TryReclaimUnresponsiveResident(){
            if(residentReclaimAttempted||!OrdinaryReclaimAllowed())return false;
            residentReclaimAttempted=true;
            residentReclaimed=StartupResidentReclaim.TryReclaim(()=>
                residentForwardedDuringReclaim=AppUrlBridge.TryForward("touchtoys://native-settings"));
            Diagnostics.State("Startup.ResidentReclaim",residentReclaimed?"Confirmed unresponsive TouchToys resident exited.":"No eligible unresponsive TouchToys resident could be retired.");
            return residentReclaimed;
        }
        bool AcquireOrdinaryInstance(int timeout){
            try{return instance.WaitOne(timeout);}
            catch(AbandonedMutexException) when(residentReclaimed||OrdinaryReclaimAllowed()){
                // WaitOne acquired the abandoned mutex. Downstream input/writer guards still apply.
                return true;
            }
        }
        if(!detachedResident&&supervisedHost==null&&!nativeSettings&&Core.OriginalHostArguments.IsOrdinaryActivation(hostArgs,startupUri,args.Arguments)){
            bool settingsWake=hostArgs.Length==1&&hostArgs[0]=="--settings"||startupUri=="touchtoys://native-settings";
            bool demandUri=!startupActivation&&BuiltinCommands.TryGetWakeCommand(startupUri,out _);int wake=startupActivation?0:settingsWake?2:demandUri?4:startupUri==null?1:0;
            OriginalHostLifecycle.ActivationResult route;
            if(startupActivation&&startupUri==null){
                // Try the configured Core route once. If the desktop is not ready,
                // start the normal Host rather than wait or park in a degraded mode.
                route=OriginalHostLifecycle.ActivateStartup(false,windowsStartupTask&&
                    !Core.OriginalHostArguments.IsStartupBrokerReentry(hostArgs));
            }else route=OriginalHostLifecycle.ActivateOrdinary(wake);
            if(demandUri&&route is OriginalHostLifecycle.ActivationResult.LaunchRequested or OriginalHostLifecycle.ActivationResult.ExistingResident or OriginalHostLifecycle.ActivationResult.Active or OriginalHostLifecycle.ActivationResult.Starting){
                if(!DesktopVisibility.Locked&&InputDesktopState.CanInteract()&&!await AppUrlBridge.ForwardWhenReadyAsync(startupUri!))
                    Diagnostics.State("UrlAction","Authorized wake did not yield a ready Host.");
                Exit();return;
            }
            if(demandUri&&route==OriginalHostLifecycle.ActivationResult.FallbackResidentApproved){Exit();return;}
            recoveryResident=route==OriginalHostLifecycle.ActivationResult.RecoveryResidentApproved;
            ordinaryBootHost=route==OriginalHostLifecycle.ActivationResult.OrdinaryResidentOnSettingsClose;
            coreFallbackRoute=route==OriginalHostLifecycle.ActivationResult.FallbackResidentApproved;
            if(coreFallbackRoute)Diagnostics.State("Core.FallbackHost","Ordinary fallback selected; keep Core until the Host reaches startup complete.");
            if(route is OriginalHostLifecycle.ActivationResult.RecoveryOnly or OriginalHostLifecycle.ActivationResult.Blocked or OriginalHostLifecycle.ActivationResult.Rejected or OriginalHostLifecycle.ActivationResult.Starting){
                Diagnostics.State("Startup.Availability",$"Core activation returned {route}; opening Settings if interactive.");
                StartWithAvailableFeatures($"Supervisor 启动状态：{route}。启动协调状态无法确认。可以重新尝试启动，或在设置中关闭极简核心模式。");
                return;
            }
            if(route==OriginalHostLifecycle.ActivationResult.Dormant&&Core.OriginalHostArguments.ShouldOpenSettingsWhenCoreDormant(startupActivation,settingsWake,startupUri)){
                Diagnostics.State("Startup.Availability","Core is dormant; opening settings without starting input services.");
                StartWithAvailableFeatures("TouchToys Core 当前处于待机状态。设置界面可以独立使用，输入功能不会在此窗口中启动。");
                return;
            }
            if(route==OriginalHostLifecycle.ActivationResult.ExistingResident&&Core.OriginalHostArguments.ForwardSettingsToExisting(startupActivation,plainInteractive,openWhenNotReady)&&startupUri==null){
                if(AppUrlBridge.TryForward("touchtoys://native-settings")){Exit();return;}
                // Formal/supervised routing can return ExistingResident before the
                // managed mutex path. Retry admission only after a verified exit.
                if(OrdinaryReclaimAllowed()&&(earlyInstanceOwned=AcquireOrdinaryInstance(0)))
                    route=OriginalHostLifecycle.ActivationResult.Legacy;
                else if(TryReclaimUnresponsiveResident())route=OriginalHostLifecycle.ActivationResult.Legacy;
                else if(residentForwardedDuringReclaim){Exit();return;}
            }
            approvedResidentRoute=route==OriginalHostLifecycle.ActivationResult.ResidentApproved||coreFallbackRoute||recoveryResident;
            if(route!=OriginalHostLifecycle.ActivationResult.Legacy&&!approvedResidentRoute&&!ordinaryBootHost){
                string? requestedUri=startupUri??(Core.OriginalHostArguments.ForwardSettingsToExisting(startupActivation,plainInteractive,settingsWake)?"touchtoys://native-settings":null);
                bool forwarded=requestedUri!=null&&(route is OriginalHostLifecycle.ActivationResult.Active or OriginalHostLifecycle.ActivationResult.ExistingResident)&&AppUrlBridge.TryForward(requestedUri);
                Diagnostics.Event("OriginalHost.Activation",$"{route}; forwarded={forwarded}");
                // Cold launch is only a request, not readiness. In dormant or
                // transitional state do not queue an action or wake a feature.
                if(!forwarded&&openWhenNotReady&&route!=OriginalHostLifecycle.ActivationResult.LaunchRequested){
                    if(route==OriginalHostLifecycle.ActivationResult.ExistingResident&&
                       AppUrlBridge.TryForward("touchtoys://native-settings")){Exit();return;}
                    StartWithAvailableFeatures($"Activation returned {route}; no resident accepted a settings request.");
                    return;
                }
                Exit();return;
            }
        }
        bool gotInstance;
        if(supervisedHost!=null){
            // Never adopt an existing ordinary instance or an abandoned owner.
            supervisedInstance=new Mutex(false,@"Local\TouchAssistant.3B00E537",out bool created);
            gotInstance=created&&supervisedInstance.WaitOne(0);
        }else if(coreFallbackRoute){
            try{gotInstance=instance.WaitOne(openWhenNotReady?0:45000);}
            catch(AbandonedMutexException){
                gotInstance=true;
                Diagnostics.State("Core.FallbackHost","Recovered abandoned Host instance mutex after Core startup failure.");
            }
        }else gotInstance=earlyInstanceOwned||AcquireOrdinaryInstance(startupUri!=null?0:Array.Exists(Environment.GetCommandLineArgs(), x => x == "--elevated-restart") ? 5000 : 0);
        if (!gotInstance) {
            string? uri=startupUri??(Core.OriginalHostArguments.ForwardSettingsToExisting(startupActivation,plainInteractive,openWhenNotReady)?"touchtoys://native-settings":null);
            bool forwarded=uri!=null&&AppUrlBridge.TryForward(uri);
            Diagnostics.Event("Application",$"Existing instance; startup request forwarded={forwarded}.");
            if(!forwarded&&TryReclaimUnresponsiveResident())gotInstance=AcquireOrdinaryInstance(0);
            if(!gotInstance){
                if(openWhenNotReady&&!forwarded&&!residentForwardedDuringReclaim)StartWithAvailableFeatures("Resident owns the instance but its settings endpoint is not ready.");
                else Exit();
                return;
            }
        }
        instanceOwned=true;
        if(detachedResident&&OriginalHostLifecycle.IsCoreFallbackRequested()){
            OriginalHostLifecycle.ReleaseDetachedAdmission();
            Diagnostics.State("Core.FallbackHost","Detached Core child retired before feature startup because the full Host fallback owns the session.");
            Exit();return;
        }
        if(detachedResident&&!OriginalHostLifecycle.ReleaseDetachedAdmission()){Environment.ExitCode=4;Exit();return;}
        // A Core guard is inherited by a live feature child even after owner
        // death. Do not start a legacy writer or input resident alongside it.
        try {
            if (Mutex.TryOpenExisting(@"Local\TouchToys.Core.Supervisor.v1", out var coreGuard)) {
                coreGuard!.Dispose();
                if(ordinaryBootHost||recoveryResident){Diagnostics.State("OriginalHost.BootActivation","Core acquired ownership concurrently; keeping the existing owner.");Exit();return;}
                if(supervisedHost==null&&!detachedResident&&!coreFallbackRoute){
                    coreFallbackRoute=true;
                    Diagnostics.State("Core.FallbackHost","Core guard appeared; try ordinary Host admission before asking Core to drain.");
                }else if(coreFallbackRoute){
                    Diagnostics.Event("Core.FallbackHost","Checking full Host admission without retiring Core.");
                }
            }
            else if(supervisedHost!=null){Environment.ExitCode=2;Exit();return;}
        } catch(Exception error) {
            Diagnostics.Error(error,"Core.SupervisorGuard");
            if(ordinaryBootHost||recoveryResident){Diagnostics.State("OriginalHost.BootActivation","Cannot confirm exclusive ownership; not starting a second resident.");Exit();return;}
            if(supervisedHost==null&&!detachedResident){
                coreFallbackRoute=true;
                Diagnostics.State("Core.FallbackHost","Core guard query failed; use the existing instance, settings and input ownership checks.");
            }else if(detachedResident)Diagnostics.Event("Core.SupervisorGuard","Continuing authorized detached Host startup; Core admission is already coordinated.");
            else{StartWithAvailableFeatures("无法确认 Core 进程状态："+error.Message+"。请重新尝试启动。");return;}
        }
        // Set up template resources after XAML activation, before creating any windows.
        StartupMemorySample("admission checks complete");
        MarkStartup("admission checks complete");
        StartupMemorySample("before icon font");
#if DEBUG
        if(hostArgs.Contains("--debug-force-icon-font-startup"))Ui.EnsureIconFontResource();
#endif
        StartupMemorySample("icon font deferred");

        queue = detachedDispatcher??DispatcherQueue.GetForCurrentThread();
        StartupMemorySample("dispatcher acquired");
        if (nativeSettings) {
            try{store = new SettingsStore(nativeWriter:nativeV2);}
            catch(Exception error){Diagnostics.Error(error,"NativeSettings.Connect");ShowNativeSettingsError(error);Exit();return;}
            if(nativeV2)UnhandledException+=(_,eventArgs)=>{
                if(eventArgs.Exception is IOException or OperationCanceledException or UnauthorizedAccessException){
                    Diagnostics.Error(eventArgs.Exception,"NativeSettings.Save");ShowNativeSettingsError(eventArgs.Exception);eventArgs.Handled=true;
                }
            };
            Localization.Use(store.Value.Language);
            settings = new SettingsWindow(store);
            installerExitSignal=InstallerExitSignal.ForPackagedHost(()=>queue.TryEnqueue(()=>settings?.Close()));
            settings.Closed += (_, _) => { installerExitSignal?.Dispose(); installerExitSignal=null; AppUrlBridge.Dispose(); store.Dispose(); Exit(); };
            AppUrlBridge.Start(uri => {
                return uri == "touchtoys://native-settings"&&queue.TryEnqueue(() => settings?.Activate());
            });
            settings.Activate();
            return;
        }
        StartupMemorySample("resources and dispatcher");
#if DEBUG
        if(startupMemoryRows!=null){DesktopVisibility.DebugMemorySample=stage=>StartupMemorySample(stage);InputDesktopState.DebugMemorySample=stage=>StartupMemorySample(stage);}
#endif
#if DEBUG
        DesktopVisibility.DebugSkipSystemEvents=hostArgs.Contains("--debug-skip-system-events");
#endif
        DesktopVisibility.Start();
#if DEBUG
        DesktopVisibility.DebugMemorySample=null;InputDesktopState.DebugMemorySample=null;
#endif
        StartupMemorySample("desktop visibility");
        MarkStartup("desktop visibility");
        bool smokeTest = Array.Exists(Environment.GetCommandLineArgs(), x => x == "--smoke-test");
        isSmokeTest = smokeTest;
        bool existingMemoryFixture=false;
#if DEBUG
        existingMemoryFixture=smokeTest&&hostArgs.Contains("--active-memory-check")&&hostArgs.Contains("--active-memory-hidden")&&hostArgs.Contains("--active-memory-existing-fixture");
#endif
        Diagnostics.Event("Application",$"启动；SmokeTest={smokeTest}；OS={System.Runtime.InteropServices.RuntimeInformation.OSDescription}");
        if (Array.IndexOf(Environment.GetCommandLineArgs(), "--extract-motion") is int motionArg && motionArg >= 0)
        {
            _ = ExtractMotion(Environment.GetCommandLineArgs()[motionArg + 1]); return;
        }
        // The native input window and legacy resident must never intercept the same input.
        try {
            edgeInputOwner = new System.Threading.EventWaitHandle(false, System.Threading.EventResetMode.ManualReset,
                @"Local\TouchToys.EdgeInput.Owner.v1", out bool acquired);
            if (!acquired) { edgeInputOwner.Dispose(); edgeInputOwner=null; Diagnostics.Event("Application","Edge input owner already active; entering UI-only recovery."); StartWithAvailableFeatures("另一个 TouchToys 进程仍持有输入所有权。当前实例不会启动输入服务。"); return; }
        } catch (Exception e) { Diagnostics.Error(e,"EdgeInput.Owner"); StartWithAvailableFeatures("无法确认输入所有权："+e.Message); return; }
        bool manualTest = Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--manual");manualTestMode=manualTest;
        try{
            store = new SettingsStore(smokeTest ? Path.Combine(AppContext.BaseDirectory, existingMemoryFixture?"active-memory-fixture":"smoke-state") :
                manualTest ? Path.Combine(AppContext.BaseDirectory, "manual-state") : null);
        }catch(Exception error){
            Diagnostics.Error(error,"Settings.WriterOwnership");
            StartWithAvailableFeatures("设置文件当前被其他进程占用或无法读取："+error.Message);return;
        }
        // Core is already gone (or never started). The feature host owns
        // instance, input-owner event and settings writer, but no input
        // service has started. Recover historical evidence here only.
        if((approvedResidentRoute||detachedResident||HasRecoveryArtifacts())&&!RecoverPreviousFeatureExit()){
            StartWithAvailableFeatures(lastRecoveryFailure??"上次退出后的系统状态尚未完成恢复。");
            return;
        }
        StartupMemorySample("settings store loaded");
        MarkStartup("settings store loaded");
        // If configuration changed after the read-only bootstrap, do not
        // silently start a paused resident under an approved tablet-only route.
        if(approvedResidentRoute&&!coreFallbackRoute&&!recoveryResident&&store.Value.RunOnlyInTabletMode){
            Diagnostics.State("OriginalHost.Activation","Configuration changed; retry activation");StartWithAvailableFeatures("启动期间设置发生变化。请重新尝试启动以重新读取配置。");return;
        }
        residentHandoffAllowed=(approvedResidentRoute&&!coreFallbackRoute)||detachedResident;
        Diagnostics.State("OriginalHost.StartupRoute",$"ApprovedResident={approvedResidentRoute}; Detached={detachedResident}; HandoffAllowed={residentHandoffAllowed}; OrdinaryBootHost={ordinaryBootHost}; TabletOnly={store.Value.RunOnlyInTabletMode}");
        Localization.Use(store.Value.Language);
        StartupMemorySample("localization");
        MarkStartup("localization");
        if((detachedResident&&hostArgs.Contains("--url-wake",StringComparer.Ordinal))||
            (recoveryResident&&TabletRuntime.WantsCore(store.Value.RunOnlyInTabletMode)&&BuiltinCommands.TryGetWakeCommand(startupUri,out _))){
            TabletRuntime.BeginDemand();demandDeadline=Environment.TickCount64+45000;
        }else if(detachedResident&&manualWake&&!detachedSettings)TabletRuntime.BeginManualWake();
        TabletRuntime.Refresh(!ordinaryBootHost&&!smokeTest&&store.Value.RunOnlyInTabletMode);
        if(detachedResident&&store.Value.RunOnlyInTabletMode&&TabletRuntime.Paused&&!detachedSettings)
            Diagnostics.State("OriginalHost.DetachedActivation","Posture changed after Core committed; starting paused and returning to Core.");
        if(supervisedHost!=null&&(!store.Value.RunOnlyInTabletMode||TabletRuntime.Paused||!supervisedHost.CanStart)){
            store.Dispose();edgeInputOwner?.Dispose();edgeInputOwner=null;DesktopVisibility.Stop();Environment.ExitCode=2;Exit();return;
        }
        if(supervisedHost!=null&&!supervisedHost.Arm(queue,Shutdown)){Shutdown();return;}
        bool ContinueStartup(){if(supervisedHost==null)return true;if(supervisedHost.CanStart&&!exiting)return true;Shutdown();return false;}
        if(!ContinueStartup())return;
        store.Changed+=RefreshTabletMode;
        Native.KeyboardInput.MinimumNeutralMs=store.Value.Gamepad.FastRepeat?22:0;
        store.Changed+=()=>Native.KeyboardInput.MinimumNeutralMs=store.Value.Gamepad.FastRepeat?22:0;
        if(Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--reset-ball")){var area=Win32.Monitor(new(0,0)).rcWork;store.Value.BallEnabled=true;store.Value.BallX=area.Left+area.Width/2;store.Value.BallY=area.Top+area.Height/2;store.Value.Opacity=1;store.Save();}
        if(Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--show-ball")){store.Value.BallEnabled=true;store.Save();}
        if (smokeTest&&!existingMemoryFixture)
        {
            store.RestoreDefaults();
            if(hostArgs.Contains("--active-memory-hidden")){store.Value.BallEnabled=false;store.Value.ArkEnabled=false;store.Value.MouseEnabled=false;}
            store.Value.Launchers.Add(new() { Name = "记事本", Target = Path.Combine(Environment.SystemDirectory, "notepad.exe") });
            store.Value.Launchers.Add(new() { Name = "录音机", Target = "Microsoft.WindowsSoundRecorder_8wekyb3d8bbwe!App" });
            store.Save();
        }
        if(existingMemoryFixture&&(store.Value.BallEnabled||store.Value.ArkEnabled||store.Value.MouseEnabled||store.Value.Gamepad.Enabled||store.Value.VirtualTouchpad.Enabled||store.Value.RunOnlyInTabletMode))
            throw new InvalidOperationException("Existing memory fixture must disable all interactive overlays and tablet-only mode.");
        StartupMemorySample("smoke fixture written");
        if(!smokeTest){try{StartupRegistration.MigrateLegacy();}catch(Exception e){Diagnostics.Error(e,"Migration.Startup");}}
        MarkStartup("startup registration checked");
        if(!ContinueStartup())return;
        if(!smokeTest&&store.Value.AutoNativeInputOpacity&&store.Value.TouchKeyboardOpacity<100)_=InputControl;
        store.Changed+=SyncVirtualTouchpadSettings;
        // Initial touchpad sync is performed by SyncGamepad -> SyncArkVisibility below.
        store.Changed+=()=>Diagnostics.State("Settings",$"Ball={store.Value.BallEnabled}; Ark={ApplicationBindings.ArkOptions(store.Value).ArkEnabled}; Guard={store.Value.CloseGuardEnabled}; DialTools={store.Value.Dial.Tools.Count}; GestureBindings={store.Value.MultiTouch.Bindings.Count}; GlobalGestures={store.Value.MultiTouch.Enabled}; EdgeGestures={store.Value.MultiTouch.EdgeEnabled}");
        if(!ContinueStartup())return;
        StartupMemorySample("settings subscriptions");
        MarkStartup("settings subscriptions");
        StartupMemorySample("keeper deferred until first XAML window");

#if DEBUG
        if(startupMemoryRows!=null)AccentTheme.DebugMemorySample=stage=>StartupMemorySample(stage);
        try{accentTheme=new AccentTheme(store);}finally{AccentTheme.DebugMemorySample=null;}
#else
        accentTheme=new AccentTheme(store);
#endif
        StartupMemorySample("accent theme");
        MarkStartup("accent theme");
#if DEBUG
        if(startupMemoryRows!=null)FloatingBall.DebugMemorySample=stage=>StartupMemorySample(stage);
        try{ball = new FloatingBall(store);}finally{FloatingBall.DebugMemorySample=null;}
#else
        ball = new FloatingBall(store);
#endif
        ball.WheelVisibilityChanged+=()=>physicalDevices?.RefreshNavigation(); ball.Trigger += index => _ = Execute(index);ball.GamepadTrigger+=index=>{var action=ApplicationBindings.BallGesture(store.Value,index);_=Execute(action,external:true);};
        if(!ContinueStartup())return;
        StartupMemorySample("ball");
        MarkStartup("ball");
        if(!smokeTest){physicalKeys=new PhysicalKeyService(store);physicalDevices=new PhysicalDeviceService(store);TabletButtons=new TabletButtonService(store);}
        lastArkEnabled=ApplicationBindings.ArkOptions(store.Value).ArkEnabled;lastBallEnabled=store.Value.BallEnabled;
#if HYBRID_ACCEPTANCE_ONLY
        if(!lastBallEnabled)ball.SetVisible(false);
#endif
        StartupMemorySample("physical services and state");
        MarkStartup("physical services and state");
#if DEBUG
        if(startupMemoryRows!=null)ShortcutArk.DebugMemorySample=stage=>StartupMemorySample(stage);
        try{ark=new ShortcutArk(store,Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--v0813-smoke"||a=="--v0814-smoke")?new HeldKeys((keys,down)=>v0813KeyEvents.Add((down?"down:":"up:")+string.Join(",",keys))):null);}finally{ShortcutArk.DebugMemorySample=null;}
#else
        ark=new ShortcutArk(store,Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--v0813-smoke"||a=="--v0814-smoke")?new HeldKeys((keys,down)=>v0813KeyEvents.Add((down?"down:":"up:")+string.Join(",",keys))):null);
#endif
        ark.Trigger+=action=>_=Execute(action,ark.TriggerOrigin);
        StartupMemorySample("ark");
        MarkStartup("ark");
        captionGuard=new CaptionTouchGuard(store);

        StartupMemorySample("caption guard");
        MarkStartup("caption guard");
        system.Notice += SystemNotice;
        StartupMemorySample("system notice subscription");
        tray = new TrayIcon();
        StartupMemorySample("tray");
        MarkStartup("tray");
        tray.PostureChanged+=RefreshTabletMode;

        if(residentHandoffAllowed)tray.ManualStandbyRequested+=()=>BeginResidentHandoff(true);

        tray.Invoked += () => DispatchHost(OpenSettings);
        tray.ContextRequested += () => DispatchHost(ShowTray);
        store.Changed += () => { if (store.Value.EdgeGestures[0].Kind == ActionKind.None) switcher?.Hide(); if (ApplicationBindings.Bottom(store.Value).Kind == ActionKind.None) overview?.Hide(); };
        store.Changed += () => { if(lastBallEnabled!=store.Value.BallEnabled){lastBallEnabled=store.Value.BallEnabled;if(lastBallEnabled)StatusHint(lastBallEnabled?"触控圆点已打开":"触控圆点已关闭");ball.SetVisible(lastBallEnabled&&center?.IsOpen!=true&&switcher?.IsOpen!=true&&overview?.IsOpen!=true);} };
        store.Changed+=()=>{if(lastArkEnabled!=ApplicationBindings.ArkOptions(store.Value).ArkEnabled){lastArkEnabled=ApplicationBindings.ArkOptions(store.Value).ArkEnabled;if(lastArkEnabled){ark?.PlaySummon();}StatusHint(lastArkEnabled?"快捷方舟已打开":"快捷方舟已关闭");}};
        if(!ContinueStartup())return;
        if (!smokeTest) { try{taskbarMode = new TaskbarMode(store);}catch(Exception e){Diagnostics.Error(e,"TaskbarMode.Start");} try{edgePolicy=new SystemEdgePolicy(store);}catch(Exception e){Diagnostics.Error(e,"EdgePolicy.Start");} }
        if(!ContinueStartup())return;
        StartupMemorySample("taskbar and callbacks");
        MarkStartup("taskbar and callbacks");
        edgeGesture = new EdgeGesture(store);
        StartupMemorySample("edge gesture");
        MarkStartup("edge gesture");
        edgeGesture.IndicatorAction+=(key,origin)=>{
            var binding=ApplicationBindings.Indicator(store.Value)[key];if(!binding.Enabled)return;
            if(binding.Kind==ActionKind.BuiltIn&&binding.Command is "PreviousApp" or "NextApp")SwitchAdjacent(binding.Command=="PreviousApp"?-1:1);
            else _=Execute(binding,origin,true,compatibilityEntry:edgeGesture?.CompatibilityActive==true?EdgeKind.Bottom:null);
        };
        store.Changed+=SyncGamepadSettings;store.Changed+=SyncSystemStatusBadgeSettings;SyncGamepad();DesktopVisibility.Changed+=SyncDesktopOverlays;
        edgeGesture.Swipe += swipe=>{if(swipe.Kind==EdgeKind.Bottom&&swipe.Phase is not (EdgePhase.Previous or EdgePhase.Next))HandleBottomSwipe(swipe);else HandleEdgeSwipe(swipe);};
        if(!ContinueStartup())return;
        StartupMemorySample("gamepad sync");
        MarkStartup("gamepad and touchpad sync");
        edgeGesture.AttachPassiveGlobalTouch((action,origin)=>_=Execute(action,origin,true));
        StartupMemorySample("passive global gestures");
        MarkStartup("global gestures");
        captionGuard.PointerInput += edgeGesture.ForwardTopRight;
        TabletRuntime.Changed+=ApplyTabletMode;
        if(TabletRuntime.Paused)ApplyTabletMode();
#if DEBUG
        if(!DesktopVisibility.DebugSkipSystemEvents)Microsoft.Win32.SystemEvents.SessionEnding += SessionEnding;
#else
        Microsoft.Win32.SystemEvents.SessionEnding += SessionEnding;
#endif

        StartupMemorySample("resident callbacks complete");
        MarkStartup("resident callbacks complete");
#if DEBUG
        if(smokeTest&&hostArgs.Contains("--startup-memory-idle-check")&&startupMemoryRows!=null){
            _=StartupIdleMemoryCheckAsync();return;
        }
#endif

        bool explicitlyOpenSettings=Core.OriginalHostArguments.InitialSettingsRequested(startupActivation,
            Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--settings"),detachedSettings);
        if(explicitlyOpenSettings)ShowSettings();
        MarkStartup("initial settings request");
        if(!smokeTest){AppUrlBridge.RegisterScheme();AppUrlBridge.Start(uri=>DispatchHostAsync(()=>HandleAppUri(uri)));if(startupUri!=null)DispatchHostAsync(()=>HandleAppUri(startupUri));}
        if(TabletRuntime.OnDemand)EnsureDemandTimer();
        if(!smokeTest)installerExitSignal=InstallerExitSignal.ForPackagedHost(()=>queue.TryEnqueue(()=>{if(!exiting)Shutdown();}));
        MarkStartup("url bridge");
        if(supervisedHost!=null&&!supervisedHost.SignalReady()){Shutdown();return;}
        MarkStartup("startup complete");
        if(Core.GestureGeometry.ShowStartupTopHint(!smokeTest,!detachedResident&&supervisedHost==null&&!coreFallbackRoute,explicitlyOpenSettings||startupUri!=null))
            edgeGesture.ShowStartupTopHint();
        lastLiveTabletPause=TabletRuntime.Paused;
        NotifyModeSwitch(Core.TabletModePolicy.OnDetachedHostReady(!smokeTest&&store.Value.ShowModeSwitchNotifications,
            detachedResident,TabletRuntime.Paused,hostArgs.Contains(Core.OriginalHostArguments.EnteredTabletModeFlag,StringComparer.Ordinal),
            hostArgs.Contains(Core.OriginalHostArguments.ColdCoreStartFlag,StringComparer.Ordinal)));
        if(coreFallbackRoute)SignalCoreFallbackHost("Ordinary Host startup complete; Core can retire.");
        if((detachedResident&&!detachedSettings||recoveryResident)&&TabletRuntime.Paused)RefreshTabletMode();
        if(startupStages!=null){
            string route=detachedResident?(manualWake?"detached-manual":"detached"):(supervisedHost!=null?"supervised":"ordinary");
            Diagnostics.Event("Host.StartupTiming",$"pid={Environment.ProcessId}; route={route}; cumulativeMsFromAppConstruction: {string.Join("; ",startupStages)}");
            queue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low,()=>{
                if(!exiting)Diagnostics.Event("Host.StartupTiming",$"pid={Environment.ProcessId}; first low-priority dispatcher callback ms={Environment.TickCount64-hostConstructionTick}");
            });
        }
        if(Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--probe-opacity"||x=="--probe-move")){ShowSettings();settings!.ShowPageForCapture(5);}
        if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--revision16-check"))_=Revision16CheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--gamepad-ui-check"))_=GamepadUiCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0820-input-smoke")){try{var legacy=GamepadKeyboard.Build(87,0x11,false,false).data.ki;var scan=GamepadKeyboard.Build(87,0x11,true,false).data.ki;var release=GamepadKeyboard.Build(87,0x11,true,true).data.ki;if(legacy.wVk!=87||legacy.wScan!=0||legacy.dwFlags!=0||scan.wVk!=0||scan.wScan!=0x11||scan.dwFlags!=8||release.dwFlags!=10)throw new InvalidOperationException("输入格式错误");File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0820-input-test.txt"),"PASS: legacy input unchanged; scan-code press/release packets correct; no input injected.");}catch(Exception e){File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0820-input-test.txt"),e.ToString());}finally{Shutdown();}}
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--status-badge-check"))_=StatusBadgeCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--panel-full-check"))_=PanelFullCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0829-visual-check"))_=V0829VisualCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0831-inertia-check"))_=V0831InertiaCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0830-settings-check"))_=V0830SettingsCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0830-input-check"))_=V0830InputCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--input-timing-check"))_=InputTimingCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--panel-top-fade-check"))_=PanelTopFadeCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--panel-side-fade-check"))_=PanelSideFadeCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--hint-style-check"))_=HintStyleCheckAsync();
#if HINT_LIFECYCLE_CHECKS
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--hint-lifecycle-check"))_=HintLifecycleCheckAsync();
#endif
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0829-input-check"))_=V0829InputCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--panel-retention-check"))_=PanelRetentionCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--host-memory-check"))_=HostMemoryCheckAsync();
#if DEBUG
        else if(smokeTest&&hostArgs.Contains("--resident-resource-dedup-check"))_=ResidentResourceDedupCheckAsync();
        else if(smokeTest&&hostArgs.Contains("--preview-stage-resolution-check"))_=PreviewStageResolutionCheckAsync();
#endif
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--active-memory-check"))_=ActiveMemoryCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--wallpaper-render-check"))_=WallpaperRenderCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--dynamic-release-check"))_=DynamicReleaseCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--icon-resource-check"))_=IconResourceCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--mouse-grip-check"))_=MouseGripCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--resource-wake-check"))_=ResourceWakeCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--preview-resource-check"))_=PreviewResourceCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--resource-study"))_=ResourceStudyAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0828-smoke"))_=V0828SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0827-smoke"))_=V0827SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0825-smoke"))_=V0825SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0824-smoke"))_=V0824SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0823-smoke"))_=V0823SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0822-smoke"))_=V0822SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0821-smoke"))_=V0821SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0820-smoke"))_=V0820SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0819-smoke"))_=V0819SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0818-smoke"))_=V0818SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0817-smoke"))_=V0817SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0816-smoke"))_=V0816SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0815-smoke"))_=V0815SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0814-smoke"))_=V0814SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0813-smoke"))_=V0813SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0812-frame"))_=V0812FrameTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0812-smoke"))_=V0812SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0811-smoke"))_=V0811SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0810-final-check"))_=V0810FinalCheck();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v0810-smoke"))_=V0810SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--glass-overview-check"))_=GlassOverviewCheckAsync();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--overview-coexistence"))_=OverviewCoexistenceTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v088-smoke"))_=V088SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v087-smoke"))_=V087SmokeTest();
        else if(smokeTest&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--v086-smoke"))_=V086SmokeTest();
        else if(Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--preview-probe"))_=PreviewProbeTest();
        else if (Array.Exists(Environment.GetCommandLineArgs(), x => x == "--edge-smoke")) _ = EdgeSmokeTest();
        else if (Array.Exists(Environment.GetCommandLineArgs(), x => x == "--smoke-test")) _ = SmokeTest();
    }
    private bool RecoverPreviousFeatureExit(){
        var result=OriginalHostLifecycle.RecoveryResult.OwnerPresent;
        try{
            if(store.OwnsExclusiveLegacyWriter&&edgeInputOwner!=null){
                result=OriginalHostLifecycle.RecoverResidentExit(false);
#if FORMAL_HYBRID && !SUPERVISOR_FUNCTIONAL_TEST
                // Formal packages do contain the native bridge. Let that bridge
                // report whether the Supervisor recovery provider is enabled.
                if(result==OriginalHostLifecycle.RecoveryResult.ProviderDisabled&&
                    instanceOwned&&supervisedInstance==null&&!DesktopVisibility.Locked&&InputDesktopState.CanInteract()&&
                    !HasLiveCoreGuard()){
                    if(!HasRecoveryArtifacts())return true;
                    if(
                    Core.SideEdgeRecoveryJournal.StandalonePath(
                        RecoveryEntryExists(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"TouchToys.supervisor-pending-exit.v1")),
                        OtherRecoveryFiles.Any(name=>RecoveryEntryExists(Path.Combine(store.StorageDirectory,name))),
                        Core.SideEdgeRecoveryJournal.NeedsRecovery(store.StorageDirectory))){
                        result=OriginalHostLifecycle.RecoveryResult.RestorePending;
                        if(SideEdgeSettings.TryRecoverStandalone(store)){
                            Diagnostics.State("OriginalHost.Recovery","Standalone side-edge recovery verified");
                            return true;
                        }
                    }
                    else result=OriginalHostLifecycle.RecoveryResult.RestorePending;
                }
                else if(result==OriginalHostLifecycle.RecoveryResult.ProviderDisabled)result=OriginalHostLifecycle.RecoveryResult.OwnerPresent;
#endif
                if(result==OriginalHostLifecycle.RecoveryResult.NoRecord)return true;
                if(result==OriginalHostLifecycle.RecoveryResult.Ready){
                    var directory=store.StorageDirectory;
                    // Never follow redirected recovery files or invent missing
                    // input state. Existing per-resource restore code verifies
                    // original values and exact window identity.
                    foreach(var name in new[]{"taskbar-restore.txt","taskbar-reveal-restore.txt","side-edge-restore.json","edge-policy-restore.txt","native-input-restore.json","touchpad-restore.json"}){
                        var path=Path.Combine(directory,name);
                        try{
                            if((File.GetAttributes(path)&(FileAttributes.ReparsePoint|FileAttributes.Directory))!=0)
                                throw new IOException("Invalid recovery journal: "+name);
                        }catch(FileNotFoundException){}
                    }
                    result=OriginalHostLifecycle.RecoveryResult.RestorePending;
                    bool taskbar=TaskbarMode.RecoverPendingExit(directory);
                    bool edges=new SystemEdgePolicy(store,restoreOnly:true).StopForHostExit();
                    bool keyboard=SystemInputControl.RecoverPendingExit(directory,"native-input-restore.json");
                    bool touchpad=SystemInputControl.RecoverPendingExit(directory,"touchpad-restore.json");
                    Diagnostics.State("OriginalHost.RecoveryResources",$"Taskbar={taskbar}; Edges={edges}; Keyboard={keyboard}; Touchpad={touchpad}");
                    if(taskbar&&edges&&keyboard&&touchpad)
                        result=OriginalHostLifecycle.RecoverResidentExit(true);
                    if(result is OriginalHostLifecycle.RecoveryResult.Recovered or OriginalHostLifecycle.RecoveryResult.NoRecord){
                        Diagnostics.State("OriginalHost.Recovery","Recovery completed after exclusive feature admission checks");
                        return true;
                    }
                }
            }
        }catch(Exception error){Diagnostics.Error(error,"OriginalHost.Recovery");}
        Diagnostics.State("OriginalHost.Recovery",result.ToString());
        string reason=result switch{
            OriginalHostLifecycle.RecoveryResult.InvalidRecord=>"历史退出记录格式未知或损坏，原记录已保留。",
            OriginalHostLifecycle.RecoveryResult.OwnerPresent=>"仍有旧进程、输入所有权或文件锁，或无法确认其状态。",
            OriginalHostLifecycle.RecoveryResult.RestorePending=>"部分系统设置或输入面板恢复尚未确认，原记录已保留。",
            _=>"无法安全归档历史退出记录。"
        };
        lastRecoveryFailure=reason;
        Diagnostics.State("OriginalHost.RecoveryBlocked",reason);
        return false;
    }
    private static bool HasLiveCoreGuard(){
        if(!Mutex.TryOpenExisting(@"Local\TouchToys.Core.Supervisor.v1",out var guard))return false;
        guard?.Dispose();return true;
    }
    private static bool RecoveryEntryExists(string path){
        try{_ = File.GetAttributes(path);return true;}
        catch(FileNotFoundException){return false;}
        catch(DirectoryNotFoundException){return false;}
        catch{return true;}
    }
    private static readonly string[] OtherRecoveryFiles=new[]{"taskbar-restore.txt","taskbar-reveal-restore.txt","edge-policy-restore.txt","native-input-restore.json","touchpad-restore.json"};
    private bool HasRecoveryArtifacts(){
        var local=Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        if(RecoveryEntryExists(Path.Combine(local,"TouchToys.supervisor-pending-exit.v1")))return true;
        var directory=SettingsStore.DirectoryPath;
        return Core.SideEdgeRecoveryJournal.NeedsRecovery(directory)||OtherRecoveryFiles
            .Any(name=>RecoveryEntryExists(Path.Combine(directory,name)));
    }    private void ReleaseStartupAdmission(){
        if(startupAdmissionReleased)return;
        startupAdmissionReleased=true;
        try{if(store is not null){store.Dispose();store=null!;}}catch(Exception error){Diagnostics.Error(error,"StartupRecovery.SettingsRelease");}
        try{edgeInputOwner?.Dispose();}catch(Exception error){Diagnostics.Error(error,"StartupRecovery.InputOwnerRelease");}
        edgeInputOwner=null;
        if(instanceOwned){try{instance.ReleaseMutex();}catch(Exception error){Diagnostics.Error(error,"StartupRecovery.InstanceRelease");}instanceOwned=false;}
        try{if(supervisedInstance!=null){supervisedInstance.Dispose();supervisedInstance=null;}else if(legacyInstance.IsValueCreated)legacyInstance.Value.Dispose();}catch(Exception error){Diagnostics.Error(error,"StartupRecovery.InstanceDispose");}
        try{DesktopVisibility.Stop();}catch(Exception error){Diagnostics.Error(error,"StartupRecovery.DesktopVisibilityStop");}
    }
    private void SignalCoreFallbackHost(string reason){
        try{
            // Signal the live Core's event only. A stale signaled handle in
            // this Host must not suppress a later, legitimate Core start.
            using var signal=EventWaitHandle.OpenExisting(OriginalHostLifecycle.CoreFallbackHostEventName);
            if(signal.Set())Diagnostics.State("Core.FallbackHost",reason);
        }catch(WaitHandleCannotBeOpenedException){
            Diagnostics.Event("Core.FallbackHost","No live Core fallback listener.");
        }catch(Exception error){
            Diagnostics.Error(error,"Core.FallbackSignal");
            Diagnostics.State("Core.FallbackHost",reason+" Fallback signal creation failed; single-instance Host admission remains active.");
        }
    }
    private void ShowStartupWithoutInput(string reason,bool interactive){
        Diagnostics.State("Startup.Availability",reason);
        ReleaseStartupAdmission();
        if(!interactive){
            Environment.ExitCode=4;
            Exit();
            return;
        }
        if(TryOpenStartupSettings()||TryOpenStartupSettings(readOnly:true))return;
        Exit();
    }

    private bool TryOpenStartupSettings(bool readOnly=false){
        if(settings!=null){settings.Activate();return true;}
        SettingsStore? startupStore=null;
        try{
            // Require the standard exclusive writer; use the explicit local
            // path so no legacy device-state migration runs in this UI host.
            startupStore=readOnly?SettingsStore.OpenStartupSnapshot(SettingsStore.DirectoryPath):
                new SettingsStore(SettingsStore.DirectoryPath,nativeWriter:false,exclusiveLegacy:true);
            Localization.Use(startupStore.Value.Language);
            bool reopen=false;
            var dispatcher=DispatcherQueue.GetForCurrentThread();
            SettingsWindow? reopenWindow=null;
            var runtime=new StartupSettingsBackend(
                ()=>{reopen=true;reopenWindow?.Close();},
                message=>reopenWindow?.ReportSettingsAvailability(message),RetryOrdinaryStartup,readOnly);
            var window=new SettingsWindow(startupStore,()=>{},()=>reopenWindow?.Close(),runtime);
            reopenWindow=window;
            store=startupStore;settings=window;
            window.Closed+=(_,_)=>{
                try{startupStore.Dispose();}catch(Exception error){Diagnostics.Error(error,"Startup.SettingsClose");}
                store=null!;settings=null;
                if(retryFromStartupSettings)LaunchOrdinaryFromStartupUi();
                else if(reopen&&dispatcher.TryEnqueue(()=>{
                    ShowStartupWithoutInput("Refreshing Settings.",true);
                }))return;
                Exit();
            };
            window.Activate();
            return true;
        }catch(Exception error){
            if(ReferenceEquals(store,startupStore)){store=null!;settings=null;}
            try{startupStore?.Dispose();}catch(Exception disposeError){Diagnostics.Error(disposeError,"Startup.AvailabilityRollback");}
            Diagnostics.State("Startup.SettingsUnavailable",error.GetType().Name);
            return false;
        }
    }

    private void RetryOrdinaryStartup(){
        if(settings!=null){
            retryFromStartupSettings=true;
            settings.Close(); // The Closed handler releases its writer before launching.
            return;
        }
        LaunchOrdinaryFromStartupUi();
        Exit();
    }

    private void LaunchOrdinaryFromStartupUi(){
        var executable=Environment.ProcessPath;
        ReleaseStartupAdmission();
        try{
            if(!string.IsNullOrWhiteSpace(executable))
                System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(executable){UseShellExecute=true});
        }catch(Exception error){Diagnostics.Error(error,"Startup.Retry");}

    }

    private async Task NativeDiagnosticCommand()
    {
        _=Ui.EnsureHostKeeper();
        try{if(Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--restore"))SystemInputControl.RestoreSaved(SettingsStore.DirectoryPath);
            else{using var nativeInput=new SystemInputControl(SettingsStore.DirectoryPath);await nativeInput.DiagnoseAsync();nativeInput.WriteReport();}}
        catch(Exception e){Diagnostics.Error(e,"NativeInput.Command");Environment.ExitCode=1;}
        finally{Ui.CloseHostKeeper();Exit();}
    }
    private bool controlGestureOwned;
    private void HandleControlGesture(EdgeSwipe swipe)
    {
        if(TabletRuntime.Paused)return;
        if(DesktopVisibility.Locked)return;
        if(swipe.Phase==EdgePhase.Begin)controlGestureOwned=center?.IsOpen!=true;
        if(!controlGestureOwned)return;
        if(swipe.Phase==EdgePhase.Begin){switcher?.Hide();overview?.Hide();center??=MakeCenter();ball.SetVisible(false);center.ShowPanel(swipe.Origin,true,swipe.Kind is EdgeKind.TopLeft or EdgeKind.TopRight,swipe.Kind);systemInitialization??=system.InitializeAsync();}
        if(swipe.Phase==EdgePhase.Update)center?.UpdateGesture(swipe.Distance);
        if(swipe.Phase is EdgePhase.End or EdgePhase.Cancel)center?.EndGesture(swipe.Velocity,swipe.Phase==EdgePhase.Cancel);
        SyncArkVisibility();
    }
    private long bottomSwipeStarted;
    private bool bottomTaskbar,bottomCards,bottomControl,bottomStartOpened;
    internal void ShowTopEdgeHint()=>edgeGesture?.ShowTopHint();
    private readonly bool useNativeCenter = Array.Exists(Environment.GetCommandLineArgs(), x => x == "--native-control-center");
    private nint nativeBottomOwner;
    private readonly bool useNativeOverview=Array.IndexOf(Environment.GetCommandLineArgs(),"--native-overview")>=0;
    private nint nativeOverviewOwner;
    private int nativeOverviewToken;

    private void FinishBottomCards(EdgeSwipe swipe,bool commit)
    {
        if (nativeOverviewOwner!=0) {
            var finish=swipe with {Phase=commit ? EdgePhase.End : EdgePhase.Cancel};
            NativeStageGesture.Forward(nativeOverviewOwner,nativeOverviewToken,finish,overview:true);
            nativeOverviewOwner=0;
        } else if (bottomCards) overview?.CompleteBottomGesture(commit);
    }
    private void HandleBottomSwipe(EdgeSwipe swipe)
    {
        if(TabletRuntime.Paused)return;
        if (nativeOverviewOwner!=0 && (DesktopVisibility.Locked || swipe.Phase==EdgePhase.Begin)) {
            FinishBottomCards(swipe,false);
            bottomCards=false;
        }
        if(nativeBottomOwner!=0){
            bool cancel=DesktopVisibility.Locked||swipe.Phase==EdgePhase.Begin;
            bool delivered=NativeBottomGesture.Update(nativeBottomOwner,swipe,cancel);
            if(cancel||!delivered||swipe.Phase is EdgePhase.End or EdgePhase.Cancel){nativeBottomOwner=0;bottomControl=false;}
            if(swipe.Phase!=EdgePhase.Begin)return;
        }
        if(DesktopVisibility.Locked)return;
        if(swipe.Phase==EdgePhase.Begin){bottomStartOpened=false;bottomSwipeStarted=Environment.TickCount64;}
        if(bottomStartOpened){if(swipe.Phase is EdgePhase.End or EdgePhase.Cancel)bottomStartOpened=false;return;}
        if(swipe.Phase==EdgePhase.Begin)bottomControl=ApplicationBindings.Bottom(store.Value).Enabled&&store.Value.MultiTouch.EdgeEnabled&&ApplicationBindings.Bottom(store.Value).Kind==ActionKind.BuiltIn&&ApplicationBindings.Bottom(store.Value).Command=="ControlCenter";
        if(bottomControl&&swipe.Phase==EdgePhase.Begin&&useNativeCenter&&center?.IsOpen!=true){
            nativeBottomOwner=NativeBottomGesture.Begin(swipe.Origin);
            if (nativeOverviewOwner!=0 && (DesktopVisibility.Locked || swipe.Phase==EdgePhase.Begin)) {
            FinishBottomCards(swipe,false);
            bottomCards=false;
        }
        if(nativeBottomOwner!=0){switcher?.Hide();overview?.Hide();return;}
        }
        if(bottomControl){HandleControlGesture(swipe);if(swipe.Phase is EdgePhase.End or EdgePhase.Cancel)bottomControl=false;return;}
        if(swipe.Phase==EdgePhase.Cancel){FinishBottomCards(swipe,false);bottomTaskbar=bottomCards=false;SyncArkVisibility();return;}
        if(!store.Value.MultiTouch.EdgeEnabled)return;
        var action=ApplicationBindings.Bottom(store.Value);if(!action.Enabled||DesktopVisibility.Locked||TabletRuntime.Paused)return;
        if(action.Kind!=ActionKind.BuiltIn||action.Command!="Overview"){if(swipe.Phase==EdgePhase.End&&swipe.Distance>=48)_=Execute(action,swipe.Origin);return;}
        if(swipe.Phase==EdgePhase.Begin){bottomTaskbar=bottomCards=false;return;}
        bool quick=swipe.Phase==EdgePhase.End&&Core.BottomGesture.QuickDesktop(swipe.Distance,Math.Max(swipe.Velocity,swipe.Distance/Math.Max(1,Environment.TickCount64-bottomSwipeStarted)),Environment.TickCount64-bottomSwipeStarted);
        if(swipe.Distance>=Core.BottomGesture.IndicatorDistance)edgeGesture?.ShowBottomIndicator();
        if(swipe.Distance>=Core.BottomGesture.TaskbarDistance&&!bottomTaskbar){bottomTaskbar=true;taskbarMode?.Reveal();}
        var monitor=Win32.Monitor(swipe.Origin).rcMonitor;
        if(Core.BottomGesture.StartMenuReached(swipe.Distance+(monitor.Bottom-swipe.Origin.Y)/Win32.Scale(swipe.Origin),monitor.Height,Win32.Scale(swipe.Origin))){
            bottomStartOpened=true;FinishBottomCards(swipe,false);bottomTaskbar=bottomCards=false;
            if(!isSmokeTest)SystemControl.SendKeys(new[]{0x5B});SyncArkVisibility();return;
        }
        if((quick||swipe.Distance>=Core.BottomGesture.CardThreshold(monitor.Height,Win32.Scale(swipe.Origin)))&&!bottomCards){
            bottomCards=true;
            if (useNativeOverview) {
                var owner=NativeStageGesture.FindResident();
                nativeOverviewToken=Random.Shared.Next(1,int.MaxValue);
                if (owner!=0 && NativeStageGesture.Forward(owner,nativeOverviewToken,
                    swipe with {Phase=EdgePhase.Begin},overview:true)) nativeOverviewOwner=owner;
            }
            if (nativeOverviewOwner==0) {
                PrepareOverview();overview??=MakeSwitcher(true);overview.Show(swipe.Origin,true,EdgeKind.Bottom);
            } else { center?.HidePanel();switcher?.Hide(); }
        }
        if(bottomCards) {
            var threshold=Core.BottomGesture.CardThreshold(monitor.Height,Win32.Scale(swipe.Origin));
            var progress=Math.Clamp((swipe.Distance-threshold)/Math.Max(24,threshold),0,1);
            if (nativeOverviewOwner!=0) NativeStageGesture.Forward(nativeOverviewOwner,nativeOverviewToken,
                swipe with {Phase=EdgePhase.Update,Distance=progress},overview:true);
            else overview?.UpdateBottomGesture(progress);
        }
        if(swipe.Phase==EdgePhase.End){var screen=Win32.Monitor(swipe.Origin).rcMonitor;int outcome=Core.BottomGesture.Release(swipe.Distance,swipe.Origin.Y,screen.Top,screen.Height,Win32.Scale(swipe.Origin));FinishBottomCards(swipe,quick||outcome==1);if(outcome==2&&!isSmokeTest)SystemControl.SendKeys(new[]{0x5B});bottomTaskbar=bottomCards=false;}
        SyncArkVisibility();
    }
    private readonly bool useNativeStage = Array.IndexOf(Environment.GetCommandLineArgs(), "--native-stage") >= 0;
    private nint nativeStageOwner;
    private int nativeStageToken;
    private EdgeKind nativeStageEdge;
    private void HandleEdgeSwipe(EdgeSwipe swipe)
    {
        if(TabletRuntime.Paused)return;
        if(swipe.Phase==EdgePhase.ActivateTop){
            if(exiting||DesktopVisibility.Locked||!InputDesktopState.CanInteract()||
               swipe.Kind is not (EdgeKind.TopLeft or EdgeKind.TopRight))return;
            var topAction=store.Value.EdgeGestures[(int)swipe.Kind];
            if(!topAction.Enabled||topAction.Kind==ActionKind.None)return;
            if(topAction.Kind==ActionKind.BuiltIn&&topAction.Command=="ControlCenter"){
                if(openingCenter||center?.IsOpen==true)return;
                switcher?.Hide();overview?.Hide();center??=MakeCenter();ball.SetVisible(false);
                center.ShowPanel(swipe.Origin,false,true,swipe.Kind,gentleGesture:true);
                systemInitialization??=system.InitializeAsync();
                SyncArkVisibility();
            }else _=Execute(topAction,swipe.Origin,compatibilityEntry:swipe.Kind);
            return;
        }
        if (nativeStageOwner != 0) {
            bool cancel = exiting || DesktopVisibility.Locked || swipe.Phase == EdgePhase.Begin;
            if (cancel || swipe.Kind == nativeStageEdge) {
                if (cancel || swipe.Phase is EdgePhase.Update or EdgePhase.End or EdgePhase.Cancel) {
                    NativeStageGesture.Forward(nativeStageOwner,nativeStageToken,swipe,cancel);
                    if (cancel || swipe.Phase != EdgePhase.Update) { nativeStageOwner=0; activeEdge=null; }
                    if (!cancel || swipe.Phase != EdgePhase.Begin) return;
                }
            }
        }
        if (exiting) return;
        if(DesktopVisibility.Locked)return;
        if (swipe.Phase is EdgePhase.Previous or EdgePhase.Next) { SwitchAdjacent(swipe.Phase == EdgePhase.Previous ? -1 : 1); return; }
        var action = swipe.Kind==EdgeKind.Bottom?ApplicationBindings.Bottom(store.Value):store.Value.EdgeGestures[(int)swipe.Kind];
        if(swipe.Phase!=EdgePhase.Update)Diagnostics.Edge($"Dispatch edge={swipe.Kind} phase={swipe.Phase} enabled={action.Enabled} kind={action.Kind} builtin={(action.Kind==ActionKind.BuiltIn?action.Command:"-")}");
        if(!action.Enabled||DesktopVisibility.Locked||TabletRuntime.Paused)return;
        bool centerAction = action.Kind == ActionKind.BuiltIn && action.Command == "ControlCenter";
        bool stageAction = action.Kind == ActionKind.BuiltIn && action.Command == "Stage";
        bool overviewAction = action.Kind == ActionKind.BuiltIn && action.Command == "Overview";
        if (swipe.Phase == EdgePhase.Begin)
        {
            bool alreadyOpen = centerAction ? center?.IsOpen == true : stageAction ? switcher?.IsOpen == true : overviewAction && overview?.IsOpen == true;
            activeEdge = alreadyOpen ? null : swipe.Kind;
        }
        if (activeEdge != swipe.Kind) return;
        if (stageAction && useNativeStage && swipe.Phase == EdgePhase.Begin) {
            var resident = NativeStageGesture.FindResident();
            nativeStageToken = Random.Shared.Next(1,int.MaxValue);
            if (resident != 0 && NativeStageGesture.Forward(resident,nativeStageToken,swipe)) {
                nativeStageOwner = resident;
                nativeStageEdge = swipe.Kind;
                center?.HidePanel();
                overview?.Hide();
                return;
            }
        }
        if (centerAction)
        {
            if (swipe.Phase == EdgePhase.Begin)
            {
                switcher?.Hide(); overview?.Hide(); center ??= MakeCenter(); ball.SetVisible(false);
                center.ShowPanel(swipe.Origin, true, swipe.Kind is EdgeKind.TopLeft or EdgeKind.TopRight, swipe.Kind,gentleGesture:swipe.CompatibilityTopPanel); systemInitialization ??= system.InitializeAsync();
            }
            if (swipe.Phase == EdgePhase.Update) center?.UpdateGesture(swipe.Distance);
            if (swipe.Phase is EdgePhase.End or EdgePhase.Cancel) center?.EndGesture(swipe.Velocity, swipe.Phase == EdgePhase.Cancel, swipe.CommitTopPanel || swipe.CompatibilityTopRight && swipe.Distance >= 18);
        }
        else if (stageAction || overviewAction)
        {
            var panel = stageAction ? switcher ??= MakeSwitcher(false) : overview ??= MakeSwitcher(true);
            if (swipe.Phase == EdgePhase.Begin) { ball.SetVisible(false); center?.HidePanel(); if (stageAction) overview?.Hide(); else PrepareOverview(); panel.Show(swipe.Origin, true,swipe.Kind,gentleGesture:swipe.CompatibilityTopPanel); }
            if (swipe.Phase == EdgePhase.Update) panel.UpdateGesture(swipe.Distance);
            if (swipe.Phase is EdgePhase.End or EdgePhase.Cancel) panel.EndGesture(swipe.Velocity, swipe.Phase == EdgePhase.Cancel,swipe.CommitTopPanel);
        }
        else if (swipe.Phase == EdgePhase.End && (swipe.Distance >= (swipe.CompatibilityTopRight ? 18 : 36))) _ = Execute(action);
        SyncArkVisibility();
        if (swipe.Phase is EdgePhase.End or EdgePhase.Cancel) activeEdge = null;
    }
    private void SwitchAdjacent(int direction)
    {
        var available = WindowCatalog.Read(); switchOrder.RemoveAll(h => !available.Exists(x => x.Handle == h));
        foreach (var item in available) if (!switchOrder.Contains(item.Handle)) switchOrder.Add(item.Handle);
        if (switchOrder.Count < 2) return;
        int index = switchOrder.IndexOf(Win32.GetForegroundWindow()); if (index < 0) index = 0;
        WindowCatalog.Activate(switchOrder[(index + direction + switchOrder.Count) % switchOrder.Count]);
        edgeGesture?.ShowBottomIndicator();
    }
    internal void RestartElevated()
    {
        try
        {
            var info = new System.Diagnostics.ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute = true, Verb = "runas", Arguments = "--elevated-restart --settings", WorkingDirectory = AppContext.BaseDirectory };
            if (System.Diagnostics.Process.Start(info) != null) Shutdown();
        }
        catch (System.ComponentModel.Win32Exception error) when (error.NativeErrorCode == 1223) { }
        catch (Exception error) { Report(Localization.T("无法重新启动：") + error.Message); }
    }
    private async Task CheckGestureSummonAsync()
    {
        var area=Win32.Monitor(ball.Center).rcWork;var point=new Win32.POINT(area.Left+area.Width/2,area.Top+area.Height/2);
        foreach(var command in new[]{"VirtualDial","BallToggle","ArkToggle"}){
            await Execute(GestureAction.BuiltIn(command),point,true);await Task.Delay(100);
            var actual=command=="VirtualDial"?dial!.Center:command=="BallToggle"?ball.Center:ark!.Center;
            if(Math.Abs(actual.X-point.X)>1||Math.Abs(actual.Y-point.Y)>1)throw new InvalidOperationException(command+" 未出现在手势中心。");
            var next=new Win32.POINT(point.X+40,point.Y+40);await Execute(GestureAction.BuiltIn(command),next,true);await Task.Delay(100);
            actual=command=="VirtualDial"?dial!.Center:command=="BallToggle"?ball.Center:ark!.Center;
            if(Math.Abs(actual.X-next.X)>1||Math.Abs(actual.Y-next.Y)>1||(command=="VirtualDial"&&!dial!.IsVisible))throw new InvalidOperationException(command+" 再次召唤未重定位。");
        }
        if(dial!.IsVisible)dial.Toggle();ApplicationBindings.ArkOptions(store.Value).ArkEnabled=false;store.Save();
    }
    internal bool CapturesUnselectedXboxWheelA(object? context)=>context is FloatingBall wheel&&wheel.CapturesUnselectedXboxWheelA;
    internal bool IsNavigationToggle(GestureAction action)=>action.Kind==ActionKind.BuiltIn&&action.Command is "Wheel" or "ControlCenter";
    private OverlayTimer? demandTimer;
    private long demandDeadline;
    private int demandActions;
    private void EnsureDemandTimer(){
        if(demandTimer!=null)return;
        demandTimer=new OverlayTimer(queue){Interval=TimeSpan.FromMilliseconds(300),IsRepeating=true};
        demandTimer.Tick+=(_,_)=>{
            if(exiting||!TabletRuntime.OnDemand){demandTimer?.Dispose();demandTimer=null;return;}
            if(demandActions!=0)return;
            bool anyOpen=TabletRuntime.AnyDemandOverlay||settings!=null||ball?.IsWheelOpen==true||center?.IsOpen==true||
                overview?.IsOpen==true||switcher?.IsOpen==true||dial?.IsVisible==true;
            if(Core.TabletModePolicy.EndUrlDemand(TabletRuntime.WantsCore(store.Value.RunOnlyInTabletMode),
                !DesktopVisibility.Locked&&InputDesktopState.CanInteract(),demandActions!=0,Environment.TickCount64<demandDeadline,anyOpen)){
                demandTimer?.Dispose();demandTimer=null;TabletRuntime.EndDemand();
                RefreshTabletMode();SyncGamepad();ark?.RefreshDemandMode();
                if(ordinaryBootHost&&TabletRuntime.WantsCore(store.Value.RunOnlyInTabletMode))OnSettingsClosedForTabletMode();
            }
        };
        demandTimer.Start();
    }
    private readonly System.Threading.SemaphoreSlim urlActions=new(1,1);
    internal async Task HandleAppUri(string raw){
        await urlActions.WaitAsync();
        try{await HandleAppUriSerial(raw);}finally{urlActions.Release();}
    }
    private async Task HandleAppUriSerial(string raw){if(exiting||!BuiltinCommands.CanTransport(raw))return;
        if(DesktopVisibility.Locked||!InputDesktopState.CanInteract())return;
        if(BuiltinCommands.TryGetWakeCommand(raw,out var demandCommand)&&
            (TabletRuntime.OnDemand||TabletRuntime.Paused)){
            if(residentHandoffPreparing||residentExitPending)return;
            if(!TabletRuntime.OnDemand){TabletRuntime.BeginDemand();RefreshTabletMode();ark?.RefreshDemandMode();}
            demandDeadline=Environment.TickCount64+1500;
            EnsureDemandTimer();demandActions++;
            try{
                if(TabletRuntime.ToggleDemandOverlay(demandCommand)){SyncGamepad();ball.SetVisible(TabletRuntime.FeatureEnabled("BallToggle",store.Value.BallEnabled));ark?.RefreshDemandMode();}
                else await Execute(new GestureAction{Kind=ActionKind.BuiltIn,Command=demandCommand},external:true);
            }finally{demandActions--;demandDeadline=Environment.TickCount64+1000;}
            return;
        }
        if (raw == "touchtoys://native-settings") { ShowSettings(); return; } if(TabletRuntime.OnDemand)return;
        if(!Uri.TryCreate(raw,UriKind.Absolute,out var uri)||!string.Equals(uri.Scheme,AppUrlBridge.Scheme,StringComparison.OrdinalIgnoreCase)){Report("URL 协议无效。");return;}
        string command=Uri.UnescapeDataString(uri.AbsolutePath.Trim('/'));
        if(string.Equals(uri.Host,"builtin",StringComparison.OrdinalIgnoreCase)||string.Equals(uri.Host,"command",StringComparison.OrdinalIgnoreCase)){
            if(!BuiltinCommands.IsKnown(command)){Report("未知的内置功能："+command);return;}
            Diagnostics.Event("UrlAction",command);
            await Execute(new GestureAction{Kind=ActionKind.BuiltIn,Command=BuiltinCommands.All.First(x=>string.Equals(x.Command,command,StringComparison.OrdinalIgnoreCase)).Command},external:true);
            return;
        }
        Report("URL 仅支持 touchtoys://builtin/<功能名>。");
    }
    internal void TriggerPhysicalKey(GestureAction action)=>BeginPhysicalKey(action);
    internal Action BeginPhysicalKey(GestureAction action,bool? wheelConfirmWithA=null,bool fromGamepad=false){
        bool released=false;Action? close=null;
        async Task Run(){
            if(released||exiting||!action.Enabled||DesktopVisibility.Locked||TabletRuntime.Paused||!InputDesktopState.CanInteract())return;
            bool wasOpen=action.Command switch{"Wheel"=>ball.IsWheelOpen,"ControlCenter"=>center?.IsOpen==true,"Stage"=>switcher?.IsOpen==true,"Overview"=>overview?.IsOpen==true,"VirtualDial"=>dial?.IsVisible==true,"Touchpad"=>store.Value.VirtualTouchpad.Enabled,"ArkToggle" or "ArkOn"=>ApplicationBindings.ArkOptions(store.Value).ArkEnabled,"BallToggle"=>store.Value.BallEnabled,"Gamepad"=>store.Value.Gamepad.Enabled,_=>false};
            if(action.Kind==ActionKind.BuiltIn&&action.Command=="Wheel")ball.ExternalConfirmWithA=wheelConfirmWithA;
            await Execute(action,external:true,gamepadWheel:fromGamepad);
            if(exiting)return;
            long wheelSession=ball.WheelSession;
            if(!wasOpen&&action.Kind==ActionKind.BuiltIn){close=action.Command switch{"Wheel"=>()=>{if(ball.WheelSession==wheelSession)ball.CloseWheel();},"ControlCenter"=>()=>center?.HidePanel(),"Stage"=>()=>switcher?.Hide(),"Overview"=>()=>overview?.Hide(),"VirtualDial"=>()=>{if(dial?.IsVisible==true)dial.Toggle();},"Touchpad"=>()=>{store.Value.VirtualTouchpad.Enabled=false;store.Save();},"ArkToggle" or "ArkOn"=>()=>{ApplicationBindings.ArkOptions(store.Value).ArkEnabled=false;store.Save();},"BallToggle"=>()=>{store.Value.BallEnabled=false;store.Save();},"Gamepad"=>()=>{store.Value.Gamepad.Enabled=false;store.Save();},_=>null};}
            if(released)close?.Invoke();
        }
        DispatchHostAsync(Run,inline:true);
        return ()=>DispatchHost(()=>{released=true;if(!exiting)close?.Invoke();close=null;},inline:true);
    }
    private async Task Execute(Core.BallActionId action){if(exiting)return;await Execute(ApplicationBindings.BallGesture(store.Value,action));}
    private async Task Execute(GestureAction action,Win32.POINT? triggerOrigin=null,bool gestureSummon=false,bool external=false,EdgeKind? compatibilityEntry=null,bool gamepadWheel=false)
    {
        using var activity=actionWork.Enter();
        if(activity==null||exiting||!action.Enabled||DesktopVisibility.Locked||TabletRuntime.Paused)return;
        Diagnostics.Event("Action",$"Kind={action.Kind}; BuiltIn={(action.Kind==ActionKind.BuiltIn?action.Command:"-")}; GestureSummon={gestureSummon}");
        try
        {
            if(gestureSummon&&triggerOrigin is {} contact&&action.Kind==ActionKind.BuiltIn&&action.Command is "VirtualDial" or "BallToggle" or "ArkToggle" or "ArkOn"){
                center?.HidePanel();switcher?.Hide();overview?.Hide();
                switch(action.Command){
                    case "VirtualDial":var wheel=EnsureDial();wheel.PositionAt(contact);if(!wheel.IsVisible)wheel.Toggle();else wheel.PlaySummon();break;
                    case "BallToggle":ball.PositionAt(contact);store.Value.BallEnabled=true;store.Save();ball.SetVisible(true);ball.PlaySummon();break;
                    default:ark?.PositionAt(contact);ApplicationBindings.ArkOptions(store.Value).ArkEnabled=true;store.Save();ark?.PlaySummon();break;
                }
                return;
            }
            switch (action.Kind)
            {
                case ActionKind.None: return;
                case ActionKind.Launch: SystemControl.Launch(action.Command); break;
                case ActionKind.Keys: if(external&&action.Keys.TrueForAll(k=>k>0&&k<256)){await KeyboardInput.ShortcutAsync(action.Keys);}else await system.KeysAsync(action.Keys); break;
                case ActionKind.BuiltIn:
                    switch (action.Command)
                    {
                        case "ControlCenter": await ShowCenter(triggerOrigin,external,compatibilityEntry); break;
                        case "TouchKeyboard": ToggleTouchKeyboard(); break;
                        case "Touchpad": ToggleTouchpad(); break;
                        case "SystemTouchpad": NativeTouchpad.Toggle(); break;
                        case "Wheel": if(external)ball.ToggleExternalWheel(gamepadWheel);else ball.ToggleWheel(); break;
                        case "Stage": gamepad?.SetSuppressed(true);ark?.SetSuppressed(true); await ball.HideAsync(); if(exiting||TabletRuntime.Paused||DesktopVisibility.Locked)return; center?.HidePanel(); overview?.Hide(); (switcher ??= MakeSwitcher(false)).Show(triggerOrigin??ball.Center,false,compatibilityEntry??(external?EdgeKind.Left:null),gentleGesture:compatibilityEntry is EdgeKind.TopLeft or EdgeKind.TopRight); break;
                        case "Overview": PrepareOverview(); (overview ??= MakeSwitcher(true)).Show(triggerOrigin??ball.Center,direction:compatibilityEntry,gentleGesture:compatibilityEntry is EdgeKind.TopLeft or EdgeKind.TopRight); SyncArkVisibility(); break;
                        case "NotificationCenter": if(external)await KeyboardInput.ShortcutAsync(new[]{0x5B, 0x4E});else SystemControl.SendKeys(new[] { 0x5B, 0x4E }); break;
                        case "ArkOn": ApplicationBindings.ArkOptions(store.Value).ArkEnabled=true;store.Save();break;
                        case "ArkOff": ApplicationBindings.ArkOptions(store.Value).ArkEnabled=false;store.Save();break;
                        case "ArkToggle": if(TabletRuntime.ToggleDemandOverlay("ArkToggle"))ark?.RefreshDemandMode();else{ApplicationBindings.ArkOptions(store.Value).ArkEnabled=!ApplicationBindings.ArkOptions(store.Value).ArkEnabled;store.Save();}break;
                        case "ArkMenu": if(!ApplicationBindings.ArkOptions(store.Value).ArkEnabled){ApplicationBindings.ArkOptions(store.Value).ArkEnabled=true;store.Save();}ark?.ToggleMenu();break;
                        case "ArkMove": ark?.EnterMove();break;
                        case "BallToggle": if(TabletRuntime.ToggleDemandOverlay("BallToggle"))ball.SetVisible(TabletRuntime.FeatureEnabled("BallToggle",store.Value.BallEnabled));else{store.Value.BallEnabled=!store.Value.BallEnabled;store.Save();}break;
                        case "VirtualDial": ShowDial(triggerOrigin); break;
                        case "Gamepad": ToggleGamepad();break;
                        case "AppSettings": OpenSettings(); break;
                        case "Move": ball.EnterMoveMode(); break;
                        case "TaskView": if(external)await KeyboardInput.ShortcutAsync(new[]{0x5B, 9});else SystemControl.SendKeys(new[] { 0x5B, 9 }); break;
                        case "NextApp": if(external)await KeyboardInput.ShortcutAsync(new[]{0x12, 9});else SystemControl.SendKeys(new[] { 0x12, 9 }); break;
                        case "PreviousApp": if(external)await KeyboardInput.ShortcutAsync(new[]{0x12, 0x10, 9});else SystemControl.SendKeys(new[] { 0x12, 0x10, 9 }); break;
                        case "StartMenu": if(!isSmokeTest)SystemControl.SendKeys(new[]{0x5B}); break;
                        case "Desktop": if(external)await KeyboardInput.ShortcutAsync(new[]{0x5B, 0x44});else SystemControl.SendKeys(new[] { 0x5B, 0x44 }); break;
                    }
                    break;
            }
        }
        catch (Exception e) { if(!exiting)Report(e.Message); Log(e); }
        finally { if(!exiting)SyncArkVisibility(); }
    }
    private void PrepareOverview()
    {
        center?.HideForSwitch();switcher?.Hide();switcher?.AppWindow.Hide();
        gamepad?.SetSuppressed(true);ball.HideForCapture();ark?.SetSuppressed(true);dial?.SetSuppressed(true);edgeGesture?.SuppressIndicator(true);
        Ui.DwmFlush(); // Exclude floating controls from the overview's background sample.
    }
    private StageSwitcherWindow MakeSwitcher(bool full)
    {
        
        var panel = new StageSwitcherWindow(full,store) { IgnoreExternalDismissal = isSmokeTest };
        panel.Dismissed += () => { SchedulePanelCleanup(); if (center?.IsOpen != true && switcher?.IsOpen != true && overview?.IsOpen != true) ball.SetVisible(true); SyncArkVisibility(); SyncSystemStatusBadge(); };
        panel.Shown += SyncSystemStatusBadge;
        return panel;
    }
    private async Task ExtractMotion(string path)
    {
        try { await MotionReference.ExtractAsync(path, Path.Combine(AppContext.BaseDirectory, "motion-frames")); }
        catch (Exception e) { File.WriteAllText(Path.Combine(AppContext.BaseDirectory, "motion-error.txt"), e.ToString()); }
        Exit();
    }
    private async Task ShowCenter(Win32.POINT? triggerOrigin=null,bool external=false,EdgeKind? compatibilityEntry=null)
    {
        if (exiting||openingCenter||TabletRuntime.Paused) return;
        if (center?.IsOpen == true) { center.HidePanel(); return; }
        openingCenter = true;
        try
        {
            center ??= MakeCenter();
            ark?.SetSuppressed(true); await ball.HideAsync();
            if (exiting||TabletRuntime.Paused) return;
            switcher?.Hide();overview?.Hide();center.ShowPanel(triggerOrigin??ball.Center,false,external,compatibilityEntry??(external?EdgeKind.TopRight:null));SyncArkVisibility();
            systemInitialization ??= system.InitializeAsync(); await systemInitialization;
        }
        finally { openingCenter = false; }
    }
    private void SystemNotice(string message)=>DispatchHost(()=>{if(!exiting)Report(message);});
    private long statusBadgeRetryAfter;
    private void SyncSystemStatusBadgeSettings(){if(store.ChangesInclude(SettingsChangeScope.Badge))SyncSystemStatusBadge();}
    private void SyncSystemStatusBadge()
    {
        if(exiting)return;
        bool show=store.Value.ShowSystemStatusBadge&&(TaskbarMode.AutoHide||manualTestMode)&&(center?.IsOpen==true||(switcher?.IsOpen==true&&!switcher.IsOverview));
        if(show){if(Environment.TickCount64<statusBadgeRetryAfter)return;try{systemInitialization??=system.InitializeAsync();statusBadge??=new SystemStatusBadge(system,store);if(!statusBadge.IsVisible)statusBadge.Show(ball.Center,center?.IsOpen==true?"ControlCenter":"Stage");else statusBadge.Raise();}catch(Exception error){statusBadgeRetryAfter=Environment.TickCount64+30000;Diagnostics.Error(error,"StatusBadge.Show");}}
        else statusBadge?.Hide();
    }
    private ControlCenterWindow MakeCenter()
    {
        
        Task? openingSnapshot=null;
        if(systemInitialization==null)systemInitialization=system.InitializeAsync(snapshot=>openingSnapshot=snapshot);
        var panel = new ControlCenterWindow(store, system,openingSnapshot:openingSnapshot) { IgnoreExternalDismissal = isSmokeTest };DesktopVisibility.AllowedWindow=Ui.Handle(panel); panel.Dismissed += () => { SchedulePanelCleanup(); if(switcher?.IsOpen!=true&&overview?.IsOpen!=true)ball.SetVisible(true); SyncArkVisibility(); SyncSystemStatusBadge(); }; panel.Shown += ()=>physicalDevices?.RefreshNavigation();panel.Dismissed+=()=>physicalDevices?.RefreshNavigation();panel.Shown += SyncSystemStatusBadge; panel.Presented += SyncSystemStatusBadge; return panel;
    }
    private OverlayTimer? panelCleanup;
    private void SchedulePanelCleanup()
    {
        if(exiting)return;
        if(panelCleanup==null){panelCleanup=new OverlayTimer(queue);panelCleanup.IsRepeating=false;panelCleanup.Interval=TimeSpan.FromSeconds(5);panelCleanup.Tick+=(_,_)=>ReleaseIdlePanels();}
        panelCleanup.Stop();panelCleanup.Start();
    }
    private void ReleaseIdlePanels()
    {
        if(exiting)return;
        bool hadCached=center is {CanReleaseResources:true}||switcher is {CanReleaseResources:true}||overview is {CanReleaseResources:true};
        if(!openingCenter&&center is {CanReleaseResources:true} cachedCenter){center=null;DesktopVisibility.AllowedWindow=0;Ui.ReleaseTitleBar(cachedCenter);cachedCenter.Close();}
        if(switcher is {CanReleaseResources:true} cachedStage){switcher=null;Ui.ReleaseTitleBar(cachedStage);cachedStage.Close();}
        if(overview is {CanReleaseResources:true} cachedOverview){overview=null;Ui.ReleaseTitleBar(cachedOverview);cachedOverview.Close();}
        // A hidden badge retains its WinUI backdrop and the SystemControl
        // instance. Retire it only after its original closing animation.
        if(statusBadge is {CanReleaseResources:true}){var old=statusBadge;statusBadge=null;old.Dispose();}
        else if(statusBadge is {IsVisible:false})SchedulePanelCleanup();
        // No panel/badge can reference this service any more. Do not race an
        // unfinished initialization or reset a service used by an opening panel.
        if(!isSmokeTest&&!openingCenter&&center==null&&statusBadge==null&&
            switcher?.IsOpen!=true&&overview?.IsOpen!=true&&systemInitialization!=null){
            if(systemInitialization.IsCompleted&&system.TryDisposeIdle()){
                var old=system;old.Notice-=SystemNotice;
                system=new SystemControl();system.Notice+=SystemNotice;
                systemInitialization=null;Diagnostics.LogResources("PanelSystemServicesReleased");
            }else SchedulePanelCleanup();
        }
        if(hadCached)Diagnostics.LogResources("IdlePanelsReleased");
        if(center is {IsOpen:false}||switcher is {IsOpen:false}||overview is {IsOpen:false})SchedulePanelCleanup();
    }
    private void RefreshTabletMode(){
        if(exiting)return;
        if(!queue.HasThreadAccess){DispatchHost(RefreshTabletMode);return;}
        if(!store.Value.ShowModeSwitchNotifications)tray?.ClearPendingNotification();
        TabletRuntime.Refresh(!ordinaryBootHost&&!isSmokeTest&&store.Value.RunOnlyInTabletMode);
        if(ordinaryBootHost)return; // Retry only from a real settings close.
        if(!residentHandoffAllowed){
            if(store.Value.RunOnlyInTabletMode&&TabletRuntime.Paused)
                Diagnostics.State("OriginalHost.ModeHandoff","Not admitted by startup route; refusing a partial tablet-only host.");
            return;
        }
        if(!store.Value.RunOnlyInTabletMode||!TabletRuntime.Paused){residentHandoffAttempted=false;return;}
        BeginResidentHandoff(false);
    }
    private void OnSettingsClosedForTabletMode(){
        if(exiting)return;
        if(!ordinaryBootHost){RefreshTabletMode();return;}
        // Each real close may request one fresh, verified handoff. Until it
        // succeeds the ordinary Host remains fully active.
        if(!residentHandoffPreparing)BeginResidentHandoff(false,fromSettingsClose:true);
    }
    private bool BeginResidentHandoff(bool manual,bool fromSettingsClose=false){
        bool retryFromSettings=ordinaryBootHost&&fromSettingsClose&&!isSmokeTest;
        if(exiting||!queue.HasThreadAccess||(!residentHandoffAllowed&&!retryFromSettings)||residentHandoffPreparing||
            (!manual&&!retryFromSettings&&residentHandoffAttempted))return false;
        bool Wanted()=>manual||Core.TabletModePolicy.ShouldEnterCore(store.Value.RunOnlyInTabletMode,
            retryFromSettings?TabletRuntime.WantsCore(store.Value.RunOnlyInTabletMode):TabletRuntime.Paused,
            settings!=null||reopeningSettings);
        if(!Wanted()||residentExitPending)return false;
        residentHandoffPreparing=residentHandoffAttempted=true;
        // Changed is inside the settings transaction. Begin only after it
        // returns; manual requests use the same bounded cleanup protocol.
        if(!DispatchHostAsync(async ()=>{
            try{
                if(exiting||residentExitPending||!Wanted()){residentHandoffAttempted=false;return;}
                var prepared=await Task.Run(()=>OriginalHostLifecycle.PrepareResidentHandoff(manual));
                if(exiting)return;
                if(prepared!=OriginalHostLifecycle.HandoffPrepareResult.Prepared){
                    bool pending=prepared==OriginalHostLifecycle.HandoffPrepareResult.PendingExit;
                    Diagnostics.State("OriginalHost.ModeHandoff",pending?"Pending exit interlock; existing resident retained":"Prepare rejected; existing resident retained");
                    if(retryFromSettings)return; // Keep the regular Host; retry on the next settings close.
                    Report(pending?"上次退出清理尚未确认，已保留当前 TouchToys，暂不能切换到 Core。":"无法切换到 Native Core，请重试。");return;
                }
                if(residentExitPending||!Wanted()){
                    bool cancelled=await Task.Run(OriginalHostLifecycle.CancelResidentHandoff);
                    Diagnostics.State("OriginalHost.ModeHandoff",cancelled?"Cancelled":"Cancel unconfirmed");if(cancelled)residentHandoffAttempted=false;return;
                }
                residentHandoff=true;Shutdown();
            }finally{
                residentHandoffPreparing=false;
                if(!exiting&&residentExitPending)Shutdown();
                else if(!exiting&&!residentHandoffAttempted&&store.Value.RunOnlyInTabletMode&&TabletRuntime.Paused)RefreshTabletMode();
            }
        })){residentHandoffPreparing=residentHandoffAttempted=false;return false;}
        return true;
    }
    private void ApplyTabletMode(){
        if(exiting||ball==null)return;
        if(TabletRuntime.Paused){
            center?.HideForSwitch();switcher?.Hide();overview?.Hide();
            ball.SetVisible(false);dial?.SetSuppressed(true);ark?.SetSuppressed(true);
            KeyboardInput.ReleaseAll();ReleaseIdlePanels();
        }else if(!DesktopVisibility.Locked&&center?.IsOpen!=true&&switcher?.IsOpen!=true&&overview?.IsOpen!=true)
            ball.SetVisible(TabletRuntime.FeatureEnabled("BallToggle",store.Value.BallEnabled));
        SyncGamepad();SyncSystemStatusBadge();
        if(lastLiveTabletPause is bool before){
            bool paused=TabletRuntime.Paused;
            lastLiveTabletPause=paused;
            NotifyModeSwitch(Core.TabletModePolicy.OnInPlaceModeChanged(!isSmokeTest&&store.Value.ShowModeSwitchNotifications,
                residentHandoffAllowed,before,paused));
        }
    }
    private void NotifyModeSwitch(Core.ModeSwitchNotice notice){
        if(notice==Core.ModeSwitchNotice.None||exiting||DesktopVisibility.Locked||tray==null)return;
        string title=notice switch{
            Core.ModeSwitchNotice.Tablet=>"已进入平板模式",
            Core.ModeSwitchNotice.MainHost=>"已切换到 TouchToys 主程序",
            Core.ModeSwitchNotice.TouchPaused=>"笔记本形态：触控功能已暂停",
            _=>"触控功能已恢复"
        };
        // Use Windows notifications rather than drawing an in-app status hint.
        // The actual installed AppUserModelId stays valid across local signing.
        if(!InputDesktopState.CanInteract())return;
        try {
            var notifier=Windows.UI.Notifications.ToastNotificationManager.CreateToastNotifier(
                #if FORMAL_DESKTOP
                "TouchToys.Desktop");
#else
                Windows.ApplicationModel.AppInfo.Current.AppUserModelId);
#endif
            if(notifier.Setting!=Windows.UI.Notifications.NotificationSetting.Enabled)return;
            var xml=new Windows.Data.Xml.Dom.XmlDocument();
            xml.LoadXml("<toast><visual><binding template='ToastGeneric'><text/></binding></visual></toast>");
            var text=xml.GetElementsByTagName("text").Item(0);
            text.AppendChild(xml.CreateTextNode(Localization.T(title)));
            var toast=new Windows.UI.Notifications.ToastNotification(xml){
                Tag="mode-switch", Group="TouchToys", ExpirationTime=DateTimeOffset.Now.AddMinutes(1)
            };
            notifier.Show(toast);
            Diagnostics.Event("Mode.Notification",notice.ToString());
        }catch(Exception error){Diagnostics.Error(error,"Mode.Notification");}
    }
    private void SyncDesktopOverlays(){
        if(exiting||ball==null)return;
        // HWND restoration alone is insufficient: the dot may have been
        // logically hidden by a panel or settings change while locked.
        bool wanted=!DesktopVisibility.Locked&&!TabletRuntime.Paused&&TabletRuntime.FeatureEnabled("BallToggle",store.Value.BallEnabled)&&
            center?.IsOpen!=true&&switcher?.IsOpen!=true&&overview?.IsOpen!=true;
        ball.ReconcileDesktopVisibility(wanted);
        SyncArkVisibility();
        Diagnostics.Event("DesktopVisibility",$"Dot reconciled; wanted={wanted}; locked={DesktopVisibility.Locked}; presented={ball.DebugDesktopVisible}");
    }
    private void SyncArkVisibility() { if(exiting)return;SyncVirtualTouchpad();bool panel=TabletRuntime.Paused||center?.IsOpen==true||switcher?.IsOpen==true||overview?.IsOpen==true;gamepad?.SetSuppressed(panel||DesktopVisibility.Locked);ark?.SetSuppressed(panel||DesktopVisibility.Locked);dial?.SetSuppressed(panel||DesktopVisibility.Locked);if(TabletRuntime.Paused||center?.IsOpen==true||switcher?.IsOpen==true||overview?.IsOpen==true)ball.SetVisible(false);edgeGesture?.SuppressIndicator(overview?.IsOpen==true); }
    private void ShowSettings()
    {
        if(exiting||DesktopVisibility.Locked)return;
        
        trayWindow?.AppWindow.Hide();
        if(settings==null){
            settings=new SettingsWindow(store,ball.ResetPosition,RequestApplicationExit);
            WindowCatalog.SettingsHandle=Ui.Handle(settings); WindowPreview.RegisterSettings(settings);
            settings.PreviewBubbles+=profile=>{ark?.Preview(profile);};
            settings.Activated+=(_,e)=>{settingsActive=e.WindowActivationState!=WindowActivationState.Deactivated;SyncArkVisibility();};
            settings.Closed+=(_,_)=>{if(!exiting&&gamepad?.Editing==true){gamepad.SetEditing(false);store.Save();}WindowCatalog.SettingsHandle=0;settings=null;settingsActive=false;SyncArkVisibility();if(isSmokeTest&&!reopeningSettings)Shutdown();else {Diagnostics.LogResources("SettingsClosed");if(!reopeningSettings)OnSettingsClosedForTabletMode();}};
        }
        // Entering real settings restores the configured tablet policy even after an explicit manual full wake.
        if(residentHandoffAllowed&&!TabletRuntime.OnDemand){TabletRuntime.EndManualWake();RefreshTabletMode();}
        Ui.PresentTemporarilyTopmost(settings);
    }
    internal void OpenSettings()=>ShowSettings();
    internal void OpenFeatureSettings(string feature){if(exiting)return;ShowSettings();settings?.ShowFeature(feature);}
    internal void ToggleTouchKeyboard()
    {
        
        NativeTouchpad.CancelDiscovery();NativeTouchKeyboard.Toggle();
        if(inputControl!=null)inputControl.ScheduleAutoApply();
        else if(store.Value.AutoNativeInputOpacity&&store.Value.TouchKeyboardOpacity<100)InputControl.ScheduleAutoApply();
    }
    internal void ReopenSettings(){if(exiting)return;ReleaseIdlePanels();if(settings==null)return;reopeningSettings=true;try{settings.Close();}finally{reopeningSettings=false;}DispatchHost(ShowSettings);}
    private VirtualTouchpad? virtualTouchpad;
    private MouseJoystickWindow? mouseJoystick,rightMouseJoystick;
    private void SyncVirtualTouchpadSettings(){if(store.ChangesInclude(SettingsChangeScope.Touchpad))SyncVirtualTouchpad();}
    private void SyncVirtualTouchpad(){if(exiting)return;if(TabletRuntime.Paused){virtualTouchpad?.Dispose();virtualTouchpad=null;return;}bool visible=!DesktopVisibility.Locked&&center?.IsOpen!=true&&overview?.IsOpen!=true&&switcher?.IsOpen!=true;
        bool padEnabled=TabletRuntime.FeatureEnabled("Touchpad",store.Value.VirtualTouchpad.Enabled);if(!padEnabled){virtualTouchpad?.Dispose();virtualTouchpad=null;}
        if(padEnabled&&virtualTouchpad==null){virtualTouchpad=new VirtualTouchpad(store);virtualTouchpad.Trigger+=action=>_=Execute(action);}virtualTouchpad?.SetVisible(padEnabled&&visible);
        // Retain saved mouse-joystick settings while the feature is temporarily hidden.
        mouseJoystick?.Dispose();mouseJoystick=null;rightMouseJoystick?.Dispose();rightMouseJoystick=null;
    }
    internal void ToggleTouchpad(){if(DesktopVisibility.Locked)return;if(TabletRuntime.ToggleDemandOverlay("Touchpad")){SyncVirtualTouchpad();return;}store.Value.VirtualTouchpad.Enabled=!store.Value.VirtualTouchpad.Enabled;store.Save();}
    internal void ShowScanner()
    {
        if(exiting)return;
        
        if(scanner==null){scanner=new QrScannerWindow();scanner.Activated+=(_,e)=>{scannerActive=e.WindowActivationState!=WindowActivationState.Deactivated;if(!exiting)SyncArkVisibility();};scanner.Closed+=(_,_)=>{scanner=null;scannerActive=false;if(!exiting)SyncArkVisibility();};}Ui.PresentTemporarilyTopmost(scanner);
    }
    internal bool DialVisible=>dial?.IsOpen==true;
    internal void ShowDial(Win32.POINT? origin=null){if(exiting||TabletRuntime.Paused)return;var wheel=EnsureDial();if(origin.HasValue&&!wheel.IsVisible)wheel.PositionAt(origin.Value);wheel.Toggle();}
    private VirtualGamepad? gamepad;
    internal void ToggleGamepad(bool fromCenter=false){if(TabletRuntime.ToggleDemandOverlay("Gamepad")){SyncGamepad();return;}store.Value.Gamepad.Enabled=!store.Value.Gamepad.Enabled;store.Save();FunctionState("摇杆和按钮",store.Value.Gamepad.Enabled,fromCenter?"\uECE9":"");}
    internal void FunctionState(string name,bool enabled,string icon){if(isSmokeTest||exiting||DesktopVisibility.Locked||TabletRuntime.Paused)return;statusHint??=new CenterHint();string label=Localization.T(enabled?"{0}已开启":"{0}已关闭",Localization.T(name));statusHint.Show(new GestureAction{Label=label,Icon=icon},ball.Center,1.5);}
    private void SyncGamepadSettings(){
        if(exiting||!store.ChangesInclude(SettingsChangeScope.Gamepad))return;
        if(store.ChangeScope==SettingsChangeScope.All){SyncGamepad();return;}
        SyncGamepadCore();
        gamepad?.SetSuppressed(TabletRuntime.Paused||DesktopVisibility.Locked||center?.IsOpen==true||switcher?.IsOpen==true||overview?.IsOpen==true);
    }
    private void SyncGamepadCore(){
        if(TabletRuntime.Paused||!TabletRuntime.FeatureEnabled("Gamepad",store.Value.Gamepad.Enabled)){gamepad?.Dispose();gamepad=null;}
        else{gamepad??=CreateGamepad();gamepad.Sync();}
    }
    private void SyncGamepad(){if(exiting)return;SyncGamepadCore();SyncArkVisibility();}
    private VirtualGamepad CreateGamepad(){var result=new VirtualGamepad(store);result.Trigger+=(action,origin)=>_=Execute(action,origin);result.Selected+=control=>settings?.SelectGamepadControl(control);result.LayoutChanged+=()=>settings?.RefreshGamepad();return result;}
    internal void EditGamepad(bool editing){if(TabletRuntime.Paused)return;store.Value.Gamepad.Enabled=true;store.Save();SyncGamepad();gamepad!.SetEditing(editing);SyncArkVisibility();if(!editing)store.Save();}
    private int lastDialTool;
    private VirtualDial EnsureDial()
    {
        if(dial==null){
            
            var wheel=new VirtualDial(store){SelectedTool=lastDialTool};dial=wheel;
            wheel.Trigger+=action=>_=Execute(action,wheel.Center);
            wheel.VisibilityChanged+=()=>{
                if(exiting)return;
                if(!wheel.IsVisible){lastDialTool=wheel.SelectedTool;DispatchHost(()=>{if(ReferenceEquals(dial,wheel)&&!wheel.IsVisible){dial=null;wheel.Dispose();}});}
                center?.SyncDialState();StatusHint(wheel.IsVisible?"虚拟 Dial 已打开":"虚拟 Dial 已关闭");SyncArkVisibility();
            };
        }
        return dial;
    }
    private void RequestApplicationExit(){
        if(exiting)return;
        if(supervisedHost==null){
            if(residentHandoffPreparing){residentExitPending=true;return;}
            Shutdown();return;
        }
        try{if(supervisedHost.RequestExit())return;}
        catch(Exception error){Diagnostics.Error(error,"OriginalHost.ExitRequest");}
        Diagnostics.State("OriginalHost.ExitRequest","Unconfirmed");
        Report("无法请求 Core 退出。");
    }
    private void ShowTray()
    {
        if(exiting)return;
        
        trayWindow?.Close();
        trayWindow = new Window { Title = "TouchToys" }; trayWindow.SystemBackdrop = new PanelBackdrop();
        var stack = new StackPanel { Spacing = 8, Padding = new Thickness(14) };
        var startup = new ToggleSwitch { OnContent=TouchAssistant.Services.Localization.T("开"),OffContent=TouchAssistant.Services.Localization.T("关"),Header = Localization.T("开机自启动"), IsOn = StartupRegistration.Enabled };
        _ = new StartupToggleBinding(startup,()=>StartupRegistration.Enabled,StartupRegistration.SetEnabledAsync,()=>!exiting&&!Ui.HostExitStarted,Report);
        stack.Children.Add(startup); stack.Children.Add(Ui.Button("退出", RequestApplicationExit)); trayWindow.Content = stack; Ui.ConfigureOverlay(trayWindow);
        trayWindow.Activated += (_, e) => { if (e.WindowActivationState == WindowActivationState.Deactivated) trayWindow?.AppWindow.Hide(); };
        Win32.GetCursorPos(out var p); var area = Win32.Monitor(p).rcWork; double dpi = Win32.Scale(p); int w = (int)(270 * dpi), h = (int)(190 * dpi);
        trayWindow.AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(Math.Clamp(p.X - w / 2, area.Left, area.Right - w), Math.Clamp(p.Y - h, area.Top, area.Bottom - h), w, h)); trayWindow.Activate();
    }
    internal void Report(string message)
    {
        message=Localization.T(message);
        Diagnostics.Event("Notice",message);
        if(!isSmokeTest&&!exiting){statusHint??=new CenterHint();statusHint.Show(new GestureAction{Label=message},ball.Center,3);}
    }
    internal static void Log(Exception error)
    {
        Diagnostics.Error(error);
    }
    private void SessionEnding(object? sender, Microsoft.Win32.SessionEndingEventArgs e) => queue.TryEnqueue(Shutdown);
    private async Task GlassOverviewCheckAsync()
    {
        var report=Path.Combine(AppContext.BaseDirectory,"glass-overview-check.txt");
        File.WriteAllText(report,DateTimeOffset.Now+" START\n");
        try{
            store.Value.PanelMaterial=PanelMaterial.Mica;store.Save();ShowSettings();await Task.Delay(1000);
            for(int i=0;i<5;i++){
                File.AppendAllText(report,$"Open {i}\n");
                await Execute(GestureAction.BuiltIn("Overview"),ball.Center);await Task.Delay(700);
                if(overview?.IsOpen!=true)throw new InvalidOperationException("Overview action did not open");
                if(i==0)CaptureUi(overview,"overview-wallpaper-fixed");
                overview.Hide();await Task.Delay(700);File.AppendAllText(report,$"Closed {i}\n");
            }
            File.AppendAllText(report,"PASS\n");
        }catch(Exception error){Environment.ExitCode=1;File.AppendAllText(report,error.ToString());}finally{Shutdown();}
    }
    private async Task OverviewCoexistenceTest()
    {
        try{
            ApplicationBindings.ArkOptions(store.Value).ArkEnabled=true;store.Save();await Task.Delay(150);store.Value.MultiTouch.EdgeEnabled=true;edgeGesture!.ShowBottomIndicator();ball.SetVisible(true);EnsureDial().Toggle();await Task.Delay(350);
            if(!ball.IsPresented||!ark!.IsPresented||!dial!.IsPresented||!edgeGesture.IsIndicatorPresented)throw new InvalidOperationException("互斥检查初始窗口没有全部出现");
            await Execute(GestureAction.BuiltIn("Overview"));await Task.Delay(400);
            if(overview?.IsOpen!=true||ball.IsPresented||ark.IsPresented||dial.IsPresented||edgeGesture.IsIndicatorPresented)throw new InvalidOperationException("后台卡片未收起全部浮层");
            CaptureUi(overview,"overview-coexistence-v089");overview.Hide();await Task.Delay(400);
            if(!ball.IsPresented||!ark.IsPresented||!dial.IsPresented)throw new InvalidOperationException("关闭后台卡片后浮层未恢复");
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v089-overview-test.json"),"PASS: ball, Dial, Ark and indicator all hidden before background capture; floating controls restored after dismissal.");
        }catch(Exception e){Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v089-overview-test.json"),e.ToString());Environment.ExitCode=1;}finally{Shutdown();}
    }
    private async Task V0812FrameTest()
    {
        try{ball.SetVisible(false);ark?.SetSuppressed(true);center??=MakeCenter();center.ShowPanel(ball.Center);await Task.Delay(500);await center.CheckV0812Async(()=>CaptureUi(center,"center-frame-default"));
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0812-frame-children.txt"),SystemPanelFrame.Children(Ui.Handle(center)));
        }catch(Exception e){Log(e);}finally{Shutdown();}
    }
    private readonly System.Collections.Generic.List<string> v0813KeyEvents=new();
#if DEBUG
    private async Task PreviewStageResolutionCheckAsync()
    {
        try{
            bool fixedSize=Environment.GetCommandLineArgs().Contains("--preview-stage-resolution-fixed");
            var tiers=new[]{1d,1.25,1.5,1.75,2,2.5}.Select(scale=>new{Scale=scale,Stage=WindowPreview.CaptureEdge(218,150,scale),Overview=WindowPreview.CaptureEdge(300,200,scale)}).ToArray();
            if(tiers[0].Stage!=224||tiers[0].Overview!=320||tiers[4].Stage!=448||tiers[4].Overview!=480)throw new InvalidOperationException("DPI capture tier mismatch");
            WindowPreview.DebugFixedPreviewResolution=fixedSize;
            ball.SetVisible(false);ark?.SetSuppressed(true);
            Ui.EnsureHostKeeper();await Task.Delay(1000);
            object Memory(){using var p=System.Diagnostics.Process.GetCurrentProcess();p.Refresh();return new{PrivateMiB=p.PrivateMemorySize64/1048576d,WorkingSetMiB=p.WorkingSet64/1048576d,ManagedBytes=GC.GetTotalMemory(false),Gen2=GC.CollectionCount(2)};}
            var results=new System.Collections.Generic.List<object>();
            foreach(bool full in new[]{false,true}){
                WindowPreview.ClearCache();await Task.Delay(1000);
                var before=Memory();
                StageSwitcherWindow? stage=new StageSwitcherWindow(full,store){IgnoreExternalDismissal=true};
                try{
                    var watch=System.Diagnostics.Stopwatch.StartNew();stage.Show(ball.Center,false,full?EdgeKind.Bottom:EdgeKind.Left);
                    double showMs=watch.Elapsed.TotalMilliseconds;
                    await Task.Delay(450);await WindowPreview.PendingWarm;await stage.WaitForPreviews();
                    double readyMs=watch.Elapsed.TotalMilliseconds;
                    int count=stage.LivePreviewCount;if(count==0)throw new InvalidOperationException("No previews");
                    stage.CheckPreviewGeometry();stage.CheckPreviewOpacity();stage.CheckNoCardInstructions();
                    await Task.Delay(500);var visible=Memory();var resolution=WindowPreview.DebugResolutionStats();var geometry=stage.PreviewGeometry();
                    await stage.CheckPreviewScrollAsync();stage.Hide();await Task.Delay(450);if(stage.LivePreviewCount!=0)throw new InvalidOperationException("Hidden stage still has previews");
                    stage.Close();stage=null;await Task.Delay(5300);
                    results.Add(new{Overview=full,Count=count,ShowMs=showMs,ReadyMs=readyMs,Resolution=resolution,Geometry=geometry,Before=before,Visible=visible,Closed=Memory()});
                }finally{stage?.Close();}
            }
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"preview-stage-resolution-check.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Fixed=fixedSize,Tiers=tiers,Panels=results}));
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"preview-stage-resolution-check.json"),error.ToString());Environment.ExitCode=1;}
        finally{WindowPreview.DebugFixedPreviewResolution=false;Shutdown();}
    }
#endif
    private async Task PreviewResourceCheckAsync()
    {
        SettingsWindow? page=null;
        try{
            var reuse=await WindowPreview.CheckReuseAsync(Ui.EnsureHostKeeper());
            page=new SettingsWindow(store,ball.ResetPosition,()=>{});WindowPreview.RegisterSettings(page);Ui.Present(page);await Task.Delay(300);var captured=await WindowPreview.LoadAsync(Ui.Handle(page),System.Threading.CancellationToken.None);if(captured==null)throw new InvalidOperationException("设置截图未生成");page.Close();page=null;await Task.Delay(100);if(WindowPreview.HasSettingsCaptureReference)throw new InvalidOperationException("关闭后保留设置截图引用");
            page=new SettingsWindow(store,ball.ResetPosition,()=>{});Ui.Present(page);await Task.Delay(100);await page.CheckSystemCloseAsync();page=null;
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"preview-resource-check.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Reuse=reuse,SettingsCaptureReleased=true,SystemClose="PASS"},new System.Text.Json.JsonSerializerOptions{WriteIndented=true}));
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"preview-resource-check.json"),error.ToString());}finally{page?.Close();Shutdown();}
    }
    private async Task Revision16CheckAsync(){var report=Path.Combine(AppContext.BaseDirectory,"revision16-check.txt");File.WriteAllText(report,DateTimeOffset.Now+" START\n");try{
        ball.SetVisible(false);await Task.Delay(300);var cancel=BeginPhysicalKey(GestureAction.BuiltIn("Wheel"));await Task.Delay(200);if(!ball.IsWheelOpen)throw new InvalidOperationException("External wheel did not open with hidden dot");var area=Win32.Monitor(ball.Center).rcMonitor;if(ball.Center.X!=area.Left+area.Width/2||ball.Center.Y!=area.Top+area.Height/2)throw new InvalidOperationException("External wheel not centered");cancel();await Task.Delay(200);if(ball.IsWheelOpen)throw new InvalidOperationException("Release failed to cancel wheel");
        TriggerPhysicalKey(GestureAction.BuiltIn("Wheel"));await Task.Delay(200);TriggerPhysicalKey(GestureAction.BuiltIn("Wheel"));await Task.Delay(200);if(ball.IsWheelOpen)throw new InvalidOperationException("Repeat binding did not close wheel");File.AppendAllText(report,"PASS external wheel open/center/release/toggle\n");
        ball.CheckGamepadWheelHintCleanup();File.AppendAllText(report,"PASS gamepad wheel hint cancel and hide\n");
        foreach(var transition in new[]{"Fade","Slide"}){store.Value.PanelTransitions["ControlCenter"]=transition;store.Value.PanelTransitions["Stage"]=transition;store.Save();center??=MakeCenter();await center.CheckGamepadNavigationAsync();switcher??=MakeSwitcher(false);switcher.Show(ball.Center,false,EdgeKind.Left);await Task.Delay(450);switcher.Hide();await Task.Delay(450);}File.AppendAllText(report,"PASS panel transitions/navigation\n");
        overview??=MakeSwitcher(true);overview.Show(ball.Center);await Task.Delay(3500);overview.CheckWallpaper();CaptureUi(overview,"revision16-overview");overview.Hide();await Task.Delay(400);File.AppendAllText(report,"PASS wallpaper draw/blur\n");
        if(!await ClockLauncher.OpenAsync())throw new InvalidOperationException("Clock activation failed");File.AppendAllText(report,"PASS Clock activation\nPASS\n");
    }catch(Exception error){File.AppendAllText(report,error.ToString());}finally{Shutdown();}}
    private async Task GamepadUiCheckAsync(){try{center??=MakeCenter();await center.CheckGamepadNavigationAsync();File.AppendAllText(Path.Combine(AppContext.BaseDirectory,"gamepad-ui-check.txt"),"PASS"+Environment.NewLine);}catch(Exception error){File.AppendAllText(Path.Combine(AppContext.BaseDirectory,"gamepad-ui-check.txt"),error.ToString());}finally{Shutdown();}}
    private async Task PanelFullCheckAsync()
    {
        try{
            store.Value.ControlCenterCornerRadius=40;store.Save();ball.SetVisible(false);center??=MakeCenter();
            foreach(var edge in new[]{EdgeKind.Right,EdgeKind.Left,EdgeKind.TopRight,EdgeKind.Bottom}){
                center.HidePanel();await Task.Delay(350);
                center.ShowPanel(ball.Center,true,edge==EdgeKind.TopRight,edge);
                center.UpdateGesture(edge is EdgeKind.Right or EdgeKind.Left?600:1200);
                await Task.Delay(1200);center.Activate();await Task.Delay(300);File.AppendAllText(Path.Combine(AppContext.BaseDirectory,"panel-region.txt"),edge+": "+SystemPanelFrame.RegionDiagnostics(Ui.Handle(center))+Environment.NewLine);CaptureUi(center!, "center-full-"+edge);if(edge==EdgeKind.Right)CaptureArea(center!,"center-full-Right-area",40);
                if(Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--panel-hold"))await Task.Delay(30000);center.EndGesture(0);await Task.Delay(300);
            }
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"panel-full-check.txt"),"PASS: full panel captured from right/left/top/bottom.");
        }catch(Exception e){Environment.ExitCode=1;Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"panel-full-check.txt"),e.ToString());}
        finally{Shutdown();}
    }
    private async Task StatusBadgeCheckAsync()
    {
        try{ball.SetVisible(false);var monitor=Win32.Monitor(ball.Center).rcMonitor;var fullscreenHost=Ui.EnsureHostKeeper();fullscreenHost.Content=new Grid{Background=new Microsoft.UI.Xaml.Media.SolidColorBrush(Windows.UI.Color.FromArgb(255,20,20,24))};fullscreenHost.AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(monitor.Left,monitor.Top,monitor.Width,monitor.Height));fullscreenHost.AppWindow.Show();statusBadge??=new SystemStatusBadge(system,store);statusBadge.Show(ball.Center);await Task.Delay(1200);CaptureUi(statusBadge!,"status-badge-check");if(Win32.GetWindowRect(Ui.Handle(statusBadge!),out var r)){int pad=(int)(40*Win32.Scale(ball.Center));using var bmp=new System.Drawing.Bitmap(r.Width+pad*2,r.Height+pad*2);using(var g=System.Drawing.Graphics.FromImage(bmp))g.CopyFromScreen(r.Left-pad,r.Top-pad,0,0,bmp.Size);bmp.Save(Path.Combine(AppContext.BaseDirectory,"status-badge-area.png"),System.Drawing.Imaging.ImageFormat.Png);}File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"status-badge-check.txt"),"PASS: badge window shown and captured; inspect status-badge-check.png. Text="+statusBadge!.RenderText+" Args="+string.Join(' ',Environment.GetCommandLineArgs()));}
        catch(Exception error){Environment.ExitCode=1;Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"status-badge-check.txt"),error.ToString());}
        finally{statusBadge?.Hide();Shutdown();}
    }
    private async Task V0829VisualCheckAsync()
    {
        try{ball.SetVisible(false);ark?.SetSuppressed(true);center=MakeCenter();await center.CheckV0829VisualAsync(name=>CaptureUi(center,name));await center.CheckRevealAsync(ball.Center,true);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0829-visual-check.json"),"PASS: media contrast in both themes; horizontal reveal geometry and dismissal thresholds. Inspect screenshots separately.");}
        catch(Exception e){Environment.ExitCode=1;Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0829-visual-check.json"),e.ToString());}finally{Shutdown();}
    }
    private async Task V0831InertiaCheckAsync()
    {
        try{ball.SetVisible(false);ark?.SetSuppressed(true);foreach(bool full in new[]{false,true}){var panel=new StageSwitcherWindow(full,store){IgnoreExternalDismissal=true};try{panel.Show(ball.Center,false,full?EdgeKind.Bottom:EdgeKind.Left);await Task.Delay(400);await panel.CheckInertiaAsync();}finally{panel.Close();}}File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0831-inertia-check.txt"),"PASS: both task lists coast after release, stop on interruption and stop timers when hidden.");}
        catch(Exception error){Environment.ExitCode=1;Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0831-inertia-check.txt"),error.ToString());}finally{Shutdown();}
    }
    private async Task V0830SettingsCheckAsync()
    {
        SettingsWindow? fixture=null;try{fixture=new SettingsWindow(store,()=>{},()=>{});fixture.Activate();await fixture.CheckV0830Async();CaptureUi(fixture,"settings-updates-v0830");File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0830-settings-check.json"),"PASS: language selector, purchase visibility, hidden mouse joystick, input settings order and Updates navigation");}
        catch(Exception error){Environment.ExitCode=1;Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0830-settings-check.json"),error.ToString());}finally{fixture?.Close();Shutdown();}
    }
    private async Task V0830InputCheckAsync()
    {
        try{
            int frames=0;using(var fade=new IdleOpacity(()=>.8,()=>.3,()=>frames++)){
                fade.Active(false);await Task.Delay(3500);if(Math.Abs(fade.Value-.3)>.01)throw new InvalidOperationException("Idle opacity not applied");int finished=frames;await Task.Delay(150);if(frames!=finished)throw new InvalidOperationException("Idle fade kept repainting");
                fade.Active(true);await Task.Delay(3200);if(Math.Abs(fade.Value-.8)>.01)throw new InvalidOperationException("Held control faded");fade.Active(false);fade.Pause();
            }
            using(var first=new GamepadShield(new(){Width=240,Height=180},0))using(var second=new GamepadShield(new(){Width=240,Height=180},1)){first.CheckResizeAndMove();second.CheckResizeAndMove();}
            store.Value.Gamepad.Enabled=true;store.Value.Gamepad.SlideInput=true;using(var fixture=new VirtualGamepad(store,(_,_)=>{})){fixture.CheckSlideInput();}
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0830-input-check.json"),"PASS: idle fade stops repainting; held controls remain visible; two shields resize and move; slide input releases correctly");
        }catch(Exception error){Environment.ExitCode=1;Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0830-input-check.json"),error.ToString());}finally{Shutdown();}
    }
    private async Task V0829InputCheckAsync()
    {
        try{
            store.Value.Gamepad.Enabled=true;store.Value.Gamepad.SlideInput=true;
            var events=new System.Collections.Generic.List<string>();using(var fixture=new VirtualGamepad(store,(keys,down)=>events.Add((down?"D":"U")+string.Join(",",keys))))fixture.CheckSlideInput();
            if(events.Count<6||!events[^1].StartsWith("U"))throw new InvalidOperationException("Recorded key releases missing");
            store.Value.Gamepad.Enabled=false;
            foreach(bool right in new[]{false,true}){using var fixture=new MouseJoystickWindow(store,right,_=>{});await fixture.CheckAsync();await fixture.CheckGripAsync();}
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0829-input-check.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Events=events,Limitations="Input recorder; physical cursor, game and IME switching require device verification."}));
        }catch(Exception e){Environment.ExitCode=1;Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0829-input-check.json"),e.ToString());}finally{Shutdown();}
    }
    private async Task WallpaperRenderCheckAsync()
    {
        string path=Path.Combine(AppContext.BaseDirectory,"wallpaper-render-check.json");
        var rows=new System.Collections.Generic.List<object>();
        try{
            ball.SetVisible(false);store.Value.ShowSystemStatusBadge=false;
            OverviewWallpaper.CheckRasterGeometry();
            for(int i=0;i<3;i++){
                overview=MakeSwitcher(true);
                var clock=System.Diagnostics.Stopwatch.StartNew();overview.Show(ball.Center);
                long show=clock.ElapsedMilliseconds;
                for(;;){
                    try{overview.CheckWallpaper();break;}
                    catch(InvalidOperationException) when(clock.ElapsedMilliseconds<5000){await Task.Delay(25);}
                }
                rows.Add(new{Iteration=i+1,ShowReturnMs=show,WallpaperReadyMs=clock.ElapsedMilliseconds});
                if(i==0){await Task.Delay(200);CaptureUi(overview,"wallpaper-render-check");}
                overview.Hide();await Task.Delay(650);
                for(int tries=0;tries<50&&overview!=null;tries++){ReleaseIdlePanels();if(overview!=null)await Task.Delay(100);}
                if(overview!=null)throw new InvalidOperationException("Overview did not retire");
            }
            for(int i=0;i<8;i++){
                var panel=MakeSwitcher(true);panel.Show(ball.Center);await Task.Delay(15);
                // Direct close exercises cancellation with an in-flight decode/filter.
                Ui.ReleaseTitleBar(panel);panel.Close();await Task.Delay(50);
            }
            await Task.Delay(600);
            File.WriteAllText(path,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Rows=rows,LayoutModes=6,RapidCloseCount=8}));
        }catch(Exception e){Environment.ExitCode=1;File.WriteAllText(path,System.Text.Json.JsonSerializer.Serialize(new{Result="FAIL",Error=e.ToString(),Rows=rows}));}
        finally{Shutdown();}
    }
    [System.Runtime.InteropServices.StructLayout(System.Runtime.InteropServices.LayoutKind.Sequential)]
    private struct ProcessMemoryEx2
    {
        public uint Size,PageFaults;
        public nuint PeakWorkingSet,WorkingSet,PeakPagedPool,PagedPool,PeakNonPagedPool,NonPagedPool,Pagefile,PeakPagefile,PrivateUsage,PrivateWorkingSet;
        public ulong SharedCommit;
    }
    [System.Runtime.InteropServices.DllImport("kernel32.dll",SetLastError=true)]
    private static extern bool K32GetProcessMemoryInfo(nint process,ref ProcessMemoryEx2 counters,uint size);
    private static ulong? PrivateWorkingSet(nint process){
        uint size=(uint)System.Runtime.InteropServices.Marshal.SizeOf<ProcessMemoryEx2>();var counters=new ProcessMemoryEx2{Size=size};
        return K32GetProcessMemoryInfo(process,ref counters,size)?(ulong)counters.PrivateWorkingSet:null;
    }
    private System.Collections.Generic.List<object>? startupMemoryRows=null;
#if DEBUG
    private async Task StartupIdleMemoryCheckAsync(){
        string report=Path.Combine(AppContext.BaseDirectory,"startup-memory-idle-check.json");
        try{
            ball.SetVisible(false);store.Value.ShowSystemStatusBadge=false;
            StartupMemorySample("idle-only baseline");
            var timeline=System.Diagnostics.Stopwatch.StartNew();
            foreach(int target in new[]{100,250,500,750,1000,1250,1500}){
                int remaining=(int)Math.Max(0,target-timeline.ElapsedMilliseconds);
                if(remaining>0)await Task.Delay(remaining);
                StartupMemorySample("idle-only +"+target+"ms");
            }
            File.WriteAllText(report,System.Text.Json.JsonSerializer.Serialize(startupMemoryRows));
        }catch(Exception error){
            Environment.ExitCode=1;
            File.WriteAllText(report,error.ToString());
        }finally{Exit();}
    }
#endif
    [System.Diagnostics.Conditional("DEBUG")]
    private void StartupMemorySample(string stage){
        if(startupMemoryRows==null)return;
        uint size=(uint)System.Runtime.InteropServices.Marshal.SizeOf<ProcessMemoryEx2>();
        var m=new ProcessMemoryEx2{Size=size};
        if(K32GetProcessMemoryInfo(new nint(-1),ref m,size))
#if DEBUG
        {
            ulong? defaultHeapAllocated=null,defaultHeapCommitted=null;
            try{var heap=NativeMemoryProbe.ReadDefaultHeap();defaultHeapAllocated=heap.Allocated;defaultHeapCommitted=heap.Committed;}catch{}
            var gc=GC.GetGCMemoryInfo();
            startupMemoryRows.Add(new{Stage=stage,PrivateWorkingSet=(ulong)m.PrivateWorkingSet,PrivateBytes=(ulong)m.PrivateUsage,WorkingSet=(ulong)m.WorkingSet,ManagedBytes=GC.GetTotalMemory(false),GCCommitted=gc.TotalCommittedBytes,DefaultHeapAllocated=defaultHeapAllocated,DefaultHeapCommitted=defaultHeapCommitted});
        }
#else
            startupMemoryRows.Add(new{Stage=stage,PrivateWorkingSet=(ulong)m.PrivateWorkingSet,PrivateBytes=(ulong)m.PrivateUsage,WorkingSet=(ulong)m.WorkingSet});
#endif
    }
#if DEBUG
    private async Task StartupResourceCheckAsync(){
        string path=Path.Combine(AppContext.BaseDirectory,"startup-resource-check.json");
        try{
            var expected=new System.Collections.Generic.Dictionary<string,string[]>(StringComparer.Ordinal);
            using(var source=System.Reflection.Assembly.GetExecutingAssembly().GetManifestResourceStream("TouchToys.Localization.tsv")!)
            using(var reader=new StreamReader(source))
                while(reader.ReadLine() is {} line){
                    if(string.IsNullOrWhiteSpace(line))continue;
                    var cells=line.Split('\t');
                    if(cells.Length==8&&!string.IsNullOrWhiteSpace(cells[0]))expected.TryAdd(cells[0],cells[1..]);
                }
            int compared=0;
            string[] codes={"zh-CN","zh-TW","en","ja","ko","de","fr","es"};
            foreach(var code in codes){
                Localization.Use(code);
                if(Localization.Count!=expected.Count||Localization.Language!=code)throw new InvalidOperationException("Locale inventory changed: "+code);
                int column=Array.IndexOf(codes,code)-1;
                foreach(var pair in expected){
                    string value=column<0?pair.Key:pair.Value[column].Length!=0?pair.Value[column]:pair.Value[1].Length!=0?pair.Value[1]:pair.Key;
                    if(!Localization.Has(pair.Key)||Localization.T(pair.Key)!=value)throw new InvalidOperationException("Locale changed: "+code+" "+pair.Key);
                    compared++;
                }
                if(Localization.T("custom label fixture")!="custom label fixture")throw new InvalidOperationException("Custom label changed");
            }
            Localization.Use("zh-Hant-TW");if(Localization.Language!="zh-TW")throw new InvalidOperationException("Traditional alias");
            Localization.Use("en-US");if(Localization.Language!="en")throw new InvalidOperationException("English alias");
            Localization.Use("unknown");if(Localization.Language!="zh-CN")throw new InvalidOperationException("Source fallback");
            int changes=0;void Changed()=>changes++;
            Localization.Changed+=Changed;Localization.Use("en");Localization.Use("en-US");Localization.Use("zh-CN");Localization.Changed-=Changed;
            if(changes!=2)throw new InvalidOperationException("Locale change event semantics");
            using var timer=new OverlayTimer(DispatcherQueue.GetForCurrentThread());
            if(timer.NativeTimerCreated||timer.IsRunning)throw new InvalidOperationException("Eager timer");
            timer.Stop();if(timer.NativeTimerCreated)throw new InvalidOperationException("Stop realized timer");
            timer.IsRepeating=false;timer.Interval=TimeSpan.FromMilliseconds(120);int hits=0;
            timer.Tick+=(_,_)=>hits++;
            timer.Start();if(!timer.NativeTimerCreated||!timer.IsRunning)throw new InvalidOperationException("Timer did not arm");
            timer.Stop();await Task.Delay(220);if(hits!=0||timer.IsRunning)throw new InvalidOperationException("Stopped timer fired");
            timer.Interval=TimeSpan.FromMilliseconds(30);timer.Start();
            for(int i=0;i<50&&hits==0;i++)await Task.Delay(20);
            if(hits!=1||timer.IsRunning)throw new InvalidOperationException("One shot did not retire");
            timer.IsRepeating=true;timer.Start();
            for(int i=0;i<50&&hits<3;i++)await Task.Delay(20);
            if(hits<3||!timer.IsRunning)throw new InvalidOperationException("Repeating timer did not fire");
            timer.Dispose();int prior=hits;timer.Start();await Task.Delay(120);
            if(timer.NativeTimerCreated||timer.IsRunning||hits!=prior)throw new InvalidOperationException("Disposed timer revived");
            File.WriteAllText(path,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Locales=codes.Length,Keys=expected.Count,Compared=compared,TimerCallbacks=hits}));
        }catch(Exception error){Environment.ExitCode=1;File.WriteAllText(path,System.Text.Json.JsonSerializer.Serialize(new{Result="FAIL",Error=error.ToString()}));}
        finally{Exit();}
    }
#endif
    private async Task MinimalMemoryCheckAsync()
    {
        var rows=new System.Collections.Generic.List<object>();Window? window=null;
        void Sample(string stage){using var p=System.Diagnostics.Process.GetCurrentProcess();rows.Add(new{Stage=stage,PrivateBytes=p.PrivateMemorySize64,PrivateWorkingSet=PrivateWorkingSet(p.Handle),WorkingSet=p.WorkingSet64,ManagedBytes=GC.GetTotalMemory(false),Handles=p.HandleCount,Threads=p.Threads.Count});}
        string path=Path.Combine(AppContext.BaseDirectory,"active-memory-Minimal.json");
        try{
            Sample("framework startup");StartupMemorySample("minimal before window");
            window=new Window{Content=new Grid()};StartupMemorySample("minimal window constructed");
            window.Activate();StartupMemorySample("minimal window activated");
            await Task.Delay(1000);Sample("minimal visible 1s");StartupMemorySample("minimal visible 1s");
            await Task.Delay(4000);Sample("minimal visible 5s");StartupMemorySample("minimal visible 5s");
            File.WriteAllText(path,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Samples=rows}));
        }catch(Exception e){Environment.ExitCode=1;File.WriteAllText(path,System.Text.Json.JsonSerializer.Serialize(new{Result="FAIL",Error=e.ToString(),Samples=rows}));}
        finally{window?.Close();StartupMemorySample("minimal window closed");if(startupMemoryRows!=null)File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"startup-memory-trace.json"),System.Text.Json.JsonSerializer.Serialize(startupMemoryRows));Exit();}
    }
#if DEBUG
    private async Task ResidentResourceDedupCheckAsync(){
        string path=Path.Combine(AppContext.BaseDirectory,"resident-resource-dedup-check.json");
        try{
            if(accentTheme==null)throw new InvalidOperationException("Missing resident resources");

            int initial=accentTheme.ResourceApplyCount;
            var brush=AccentTheme.Brush;
            var priorColor=brush.Color;
            bool originalSystem=store.Value.UseSystemAccent;string originalAccent=store.Value.AccentColor;
            int events=0;void Changed()=>events++;
            AccentTheme.Changed+=Changed;
            try{
                for(int i=0;i<8;i++)store.Save();
                if(accentTheme.ResourceApplyCount!=initial||events!=0)throw new InvalidOperationException("Unchanged accent republished resources");
                string color=priorColor==AccentTheme.Parse("#123456")?"#654321":"#123456";
                store.Value.UseSystemAccent=false;store.Value.AccentColor=color;store.Save();
                if(accentTheme.ResourceApplyCount!=initial+1||events!=1||brush.Color!=AccentTheme.Parse(color))
                    throw new InvalidOperationException("Changed accent not applied");
                foreach(var key in new[]{"AppAccentBrush","AccentFillColorDefaultBrush","AccentFillColorSecondaryBrush","AccentFillColorTertiaryBrush","SliderTrackValueFill","ToggleSwitchFillOn"})
                    if(!ReferenceEquals(Resources[key],brush))throw new InvalidOperationException("Accent brush resource identity changed: "+key);
                foreach(var key in new[]{"SystemAccentColor","SystemAccentColorLight1","SystemAccentColorLight2","SystemAccentColorLight3","SystemAccentColorDark1","SystemAccentColorDark2","SystemAccentColorDark3"})
                    if(Resources[key] is not Windows.UI.Color actual||actual!=brush.Color)throw new InvalidOperationException("Accent color resource changed: "+key);
                for(int i=0;i<8;i++)store.Save();
                if(accentTheme.ResourceApplyCount!=initial+1||events!=1)throw new InvalidOperationException("Unchanged custom accent republished");
            }finally{AccentTheme.Changed-=Changed;store.Value.UseSystemAccent=originalSystem;store.Value.AccentColor=originalAccent;store.Save();}
            File.WriteAllText(path,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",UnchangedSaves=16,ColorChangeEvents=events}));
        }catch(Exception error){Environment.ExitCode=1;File.WriteAllText(path,System.Text.Json.JsonSerializer.Serialize(new{Result="FAIL",Error=error.ToString()}));}
        finally{Shutdown();}
    }
#endif
#if DEBUG
    private void SettingsUtf8LoadCheck(){
        const string report="settings-utf8-load-check.json";
        try{
            var source=new Settings();source.Normalize();
            source.Launchers.Add(new(){Name="fixture",Target="fixture.exe"});
            var options=new System.Text.Json.JsonSerializerOptions{WriteIndented=true};
            var original=System.Text.Json.JsonSerializer.Serialize(source,options);
            var dir=Path.Combine(AppContext.BaseDirectory,"settings-utf8-load-fixture");Directory.CreateDirectory(dir);
            var path=Path.Combine(dir,"settings.json");
            var rows=new System.Collections.Generic.List<object>();
            void Compare(string name, byte[] bytes){
                File.WriteAllBytes(path,bytes);
                string oldText=File.ReadAllText(path);
                var expected=System.Text.Json.JsonSerializer.Deserialize(oldText,SettingsJsonContext.Default.Settings)??new();expected.Normalize();
                using var actual=new SettingsStore(dir);
                var a=System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(expected,options);
                var b=System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(actual.Value,options);
                if(!a.AsSpan().SequenceEqual(b.AsSpan()))throw new InvalidOperationException("Decoding mismatch: "+name);
                rows.Add(new{Name=name,Identical=true,Bytes=bytes.Length});
            }
            var encodings=new System.Text.Encoding[]{new System.Text.UTF8Encoding(false),new System.Text.UTF8Encoding(true),new System.Text.UnicodeEncoding(false,true),new System.Text.UnicodeEncoding(true,true),new System.Text.UTF32Encoding(false,true),new System.Text.UTF32Encoding(true,true)};
            foreach(var encoding in encodings){
                var bytes=encoding.GetPreamble().Concat(encoding.GetBytes(original)).ToArray();
                Compare(encoding.WebName+" BOM="+encoding.GetPreamble().Length,bytes);
            }
            var invalid=System.Text.Encoding.UTF8.GetBytes(original.Replace("fixture","INVALID_UTF8_MARKER"));
            var marker=System.Text.Encoding.UTF8.GetBytes("INVALID_UTF8_MARKER");
            int index=invalid.AsSpan().IndexOf(marker);
            if(index<0)throw new InvalidOperationException("Invalid fixture marker not found");
            invalid[index]=0xff;Compare("invalid UTF8 replacement",invalid);
            File.WriteAllText(path,original,new System.Text.UTF8Encoding(false));
            using(var actual=new SettingsStore(dir)){
                SettingsChangeScope scope=SettingsChangeScope.None;
                actual.Changed+=()=>scope=actual.ChangeScope;
                actual.Value.ShowSystemStatusBadge=!actual.Value.ShowSystemStatusBadge;actual.Save();
                if(scope!=SettingsChangeScope.Badge)throw new InvalidOperationException("Change detection baseline mismatch: "+scope);
            }
            SmokeReportMetadata.Write(AppContext.BaseDirectory,report,AppVersion.Current,new{Result="PASS",Rows=rows,Scope="Badge"});
        }catch(Exception error){Environment.ExitCode=1;SmokeReportMetadata.Write(AppContext.BaseDirectory,report,AppVersion.Current,new{Result="FAIL",Error=error.ToString()});}
        finally{Exit();}
    }
#endif
    private static Task WaitOnDispatcherAsync(int milliseconds){
        var completion=new TaskCompletionSource<bool>();
        var timer=DispatcherQueue.GetForCurrentThread().CreateTimer();
        timer.Interval=TimeSpan.FromMilliseconds(milliseconds);timer.IsRepeating=false;
        timer.Tick+=(_,_)=>{timer.Stop();completion.TrySetResult(true);};timer.Start();
        return completion.Task;
    }    private async Task ActiveMemoryCheckAsync()
    {
        string[] args=Environment.GetCommandLineArgs();
        string scenario=Array.Exists(args,x=>x=="--active-memory-settings")?"Settings":Array.Exists(args,x=>x=="--active-memory-center")?"Center":"Empty";
        string file=Path.Combine(AppContext.BaseDirectory,"active-memory-"+scenario+".json");
        var samples=new System.Collections.Generic.List<object>();
        Window? page=null;
#if DEBUG
        var nativeHeapRows=new System.Collections.Generic.List<object>();
#endif
        void Sample(string stage){
#if DEBUG
            if(args.Contains("--active-memory-native-heap")){
                nativeHeapRows.Add(NativeMemoryProbe.Read(stage));
                File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"native-heap-memory.json"),System.Text.Json.JsonSerializer.Serialize(nativeHeapRows));
            }
#endif
            using var p=System.Diagnostics.Process.GetCurrentProcess();var gc=GC.GetGCMemoryInfo();
            samples.Add(new{Stage=stage,PrivateBytes=p.PrivateMemorySize64,PrivateWorkingSet=PrivateWorkingSet(p.Handle),WorkingSet=p.WorkingSet64,ManagedBytes=GC.GetTotalMemory(false),GCCommitted=gc.TotalCommittedBytes,Handles=p.HandleCount,Threads=p.Threads.Count,GDI=GetGuiResources(p.Handle,0),USER=GetGuiResources(p.Handle,1)});
            File.WriteAllText(file,System.Text.Json.JsonSerializer.Serialize(new{Result="RUNNING",Scenario=scenario,Samples=samples}));
        }
        try{
            ball.SetVisible(false);store.Value.ShowSystemStatusBadge=false;
            if(args.Contains("--active-memory-dispatcher-wait"))await WaitOnDispatcherAsync(1500);else await Task.Delay(1500);Sample("startup");
#if DEBUG
            StartupMemorySample("idle after 1.5s");
            if(startupMemoryRows!=null)File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"startup-memory-trace.json"),System.Text.Json.JsonSerializer.Serialize(startupMemoryRows));
#endif
#if DEBUG
            if(args.Contains("--active-memory-service-isolation")&&args.Contains("--active-memory-existing-fixture")&&startupMemoryRows!=null){
                var sequential=args.Contains("--active-memory-service-sequential");
                if(sequential)SystemControl.DebugInitializeMemorySample=stage=>StartupMemorySample(stage);
                try{
                    StartupMemorySample("service before initialization");
                    systemInitialization=system.InitializeAsync();await systemInitialization;
                    StartupMemorySample("service initialized");await Task.Delay(5000);Sample("service active 5s");
                    StartupMemorySample("service active 5s");
                    bool retired=false;for(int i=0;i<50;i++){if(system.TryDisposeIdle()){retired=true;break;}await Task.Delay(100);}
                    if(!retired)throw new InvalidOperationException("Service retirement incomplete");
                    system=new SystemControl();system.Notice+=SystemNotice;systemInitialization=null;
                    await Task.Delay(5000);Sample("service retired 5s");
                    StartupMemorySample("service retired 5s");
                    File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"service-memory-trace.json"),System.Text.Json.JsonSerializer.Serialize(startupMemoryRows));
                    File.WriteAllText(file,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Scenario="Service",Sequential=sequential,Samples=samples}));return;
                }finally{SystemControl.DebugInitializeMemorySample=null;}
            }
#endif
#if DEBUG
            if(args.Contains("--active-memory-edge-factory")){
                bool factoryEnabled=args.Contains("--active-memory-edge-factory-lazy");
                var visits=new System.Collections.Generic.List<object>();var frames=new System.Collections.Generic.List<object>();
                SettingsWindow.EdgeProbeKey? key=null;double[]? heights=null;double extent=0;
                for(int cycle=0;cycle<2;cycle++){
                    page=new SettingsWindow(store,()=>{},()=>{});Ui.Present(page);page.Activate();
                    var edgePage=(SettingsWindow)page;await Task.Delay(750);
                    bool lazy=cycle==1&&factoryEnabled;
                    if(lazy)edgePage.EnableEdgeFactoryProbe();
                    var watch=System.Diagnostics.Stopwatch.StartNew();
                    var actual=edgePage.CaptureEdgeProbeKey();
                    if(cycle==1&&actual!=key)throw new InvalidOperationException("Factory layout cache key mismatch");
                    ScrollViewer view;ItemsRepeater? repeater;int count;
                    if(lazy){var p=edgePage.PrepareFactoryEdgeProbe(heights!);view=p.View;repeater=p.Repeater;count=p.Count;}
                    else{var p=edgePage.PrepareEdgeViewportProbe(cycle==1,false,heights==null?null:(double[])heights.Clone());view=p.View;repeater=p.Repeater;count=p.Count;}
                    edgePage.ShowPageForCapture(4,1);((FrameworkElement)edgePage.Content).UpdateLayout();watch.Stop();
                    await Task.Delay(750);
                    void Observe(string stage,double ms){
                        Sample(stage);
                        visits.Add(new{Cycle=cycle,Stage=stage,Milliseconds=ms,Offset=view.VerticalOffset,Extent=view.ExtentHeight,Realized=repeater==null?count:Enumerable.Range(0,count).Count(i=>repeater.TryGetElement(i)!=null),TailCreated=lazy?edgePage.EdgeFactoryTailCreated:15});
                    }
                    Observe("edge first "+cycle,watch.Elapsed.TotalMilliseconds);
                    if(lazy&&edgePage.EdgeFactoryTailCreated!=0)throw new InvalidOperationException("Factory created unseen tail items");
                    if(cycle==0){key=actual;heights=edgePage.CaptureEdgeItemHeights();extent=view.ExtentHeight;}
                    else{
                        if(Math.Abs(view.ExtentHeight-extent)>1)throw new InvalidOperationException("Factory initial extent mismatch");
                        double maximum=view.ScrollableHeight;
                        for(double offset=120;offset<maximum+120;offset+=120){
                            double request=Math.Min(offset,maximum);
                            watch.Restart();view.ChangeView(null,request,null,true);((FrameworkElement)edgePage.Content).UpdateLayout();watch.Stop();
                            frames.Add(new{Requested=request,Actual=view.VerticalOffset,Extent=view.ExtentHeight,Milliseconds=watch.Elapsed.TotalMilliseconds,TailCreated=lazy?edgePage.EdgeFactoryTailCreated:15});
                            if(Math.Abs(view.ExtentHeight-extent)>1)throw new InvalidOperationException("Intermediate extent drift");
                            await Task.Delay(60);
                        }
                        await Task.Delay(300);Observe("full scroll",0);
                        if(Math.Abs(view.ExtentHeight-extent)>1)throw new InvalidOperationException("Factory scroll extent mismatch");
                        view.ChangeView(null,0,null,true);await Task.Delay(750);Observe("return top",0);
                        if(view.VerticalOffset>1)throw new InvalidOperationException("Factory did not return to top");
                        var down=store.Value.IndicatorActions["Down"];bool prior=down.Enabled;
                        if(lazy)down.Enabled=!prior;
                        var last=repeater!.GetOrCreateElement(count-1) as FrameworkElement??throw new InvalidOperationException("Last element unavailable");
                        last.StartBringIntoView(new BringIntoViewOptions{AnimationDesired=false});await Task.Delay(500);Observe("last",0);
                        if(!last.IsLoaded)throw new InvalidOperationException("Last element not loaded");
                        bool current=down.Enabled;down.Enabled=prior;
                        if(!edgePage.CheckFactoryLastEditor(last,current))throw new InvalidOperationException("Last editor title/model state mismatch");
                        last=null!;
                    }
                    await edgePage.CheckSystemCloseAsync();page=null;edgePage=null!;view=null!;repeater=null;
                    await Task.Delay(2000);Sample("closed "+cycle);
                }
                File.WriteAllText(file,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Scenario="EdgeFactory",FactoryEnabled=factoryEnabled,Samples=samples,Visits=visits,Frames=frames}));return;
            }
            if(args.Contains("--active-memory-edge-cache")){
                bool cacheEnabled=!args.Contains("--active-memory-edge-cache-baseline");
                var results=new System.Collections.Generic.List<object>();
                SettingsWindow.EdgeProbeKey? cacheKey=null;double[]? cacheHeights=null;double originalExtent=0;
                bool liveResize=args.Contains("--active-memory-edge-cache-live-resize");
                bool preserveControls=args.Contains("--active-memory-edge-cache-preserve-controls");
                for(int cycle=0;cycle<(liveResize?2:4);cycle++){
                    page=new SettingsWindow(store,()=>{},()=>{});Ui.Present(page);page.Activate();
                    var cachedPage=(SettingsWindow)page;
                    await Task.Delay(750);
                    if(cycle==2){
                        var oldSize=cachedPage.AppWindow.Size;
                        cachedPage.AppWindow.Resize(new Windows.Graphics.SizeInt32(Math.Max(720,oldSize.Width-250),oldSize.Height));
                        await Task.Delay(350);
                    }
                    var action=store.Value.IndicatorActions["Up"];var priorKind=action.Kind;
                    if(cycle==3)action.Kind=priorKind==ActionKind.Keys?ActionKind.BuiltIn:ActionKind.Keys;
                    var key=cachedPage.CaptureEdgeProbeKey();
                    var timer=System.Diagnostics.Stopwatch.StartNew();
                    var prepared=cycle==0||!cacheEnabled?cachedPage.PrepareCachedEdgeProbe(key,Array.Empty<double>()):cachedPage.PrepareCachedEdgeProbe(cacheKey!,cacheHeights!);
                    cachedPage.ShowPageForCapture(4,1);((FrameworkElement)cachedPage.Content).UpdateLayout();timer.Stop();
                    var view=prepared.View;var repeater=prepared.Repeater;
                    await Task.Delay(750);Sample("edge cycle "+cycle);
                    int realized=repeater==null?prepared.Count:Enumerable.Range(0,prepared.Count).Count(i=>repeater.TryGetElement(i)!=null);
                    results.Add(new{Cycle=cycle,Key=key,Hit=prepared.Hit,Extent=view.ExtentHeight,Realized=realized,Count=prepared.Count,Milliseconds=timer.Elapsed.TotalMilliseconds});
                    if(cycle==0){cacheKey=key;cacheHeights=cachedPage.CaptureEdgeItemHeights();originalExtent=view.ExtentHeight;}
                    if(prepared.Hit!=(cacheEnabled&&cycle==1))throw new InvalidOperationException("Unexpected cache decision for cycle "+cycle);
                    if(cycle==1&&liveResize){
                        view.ChangeView(null,view.ScrollableHeight*.75,null,true);await Task.Delay(350);
                        var focused=cachedPage.FocusEdgeViewportProbe(view);
                        await Task.Delay(150);
                        if(focused==null||!ReferenceEquals(Microsoft.UI.Xaml.Input.FocusManager.GetFocusedElement(view.XamlRoot),focused))throw new InvalidOperationException("No focusable edge control");
                        var originalElements=(view.Content is StackPanel panel?panel.Children.ToArray():((UIElement[])repeater!.ItemsSource));
                        double offsetBefore=view.VerticalOffset,initialWidth=view.ActualWidth;
                        bool restored=false,queued=false;double fallbackOffset=0,lastStableOffset=offsetBefore;
                        void OnStableScroll(object? sender,ScrollViewerViewChangedEventArgs e){if(!queued&&Math.Abs(view.ActualWidth-initialWidth)<=1)lastStableOffset=view.VerticalOffset;}
                        void OnWidthChanged(object sender,SizeChangedEventArgs e){
                            if(repeater==null||queued||Math.Abs(e.NewSize.Width-initialWidth)<=1)return;
                            queued=true;
                            cachedPage.DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low,()=>{
                                if(repeater==null)return;
                                fallbackOffset=lastStableOffset;
                                if(preserveControls)cachedPage.ExpandEdgeViewportProbe(view,repeater,lastStableOffset);
                                else {cachedPage.RestoreEdgeViewportProbe(view,repeater,lastStableOffset);repeater=null;}
                                restored=true;
                            });
                        }
                        view.SizeChanged+=OnWidthChanged;view.ViewChanged+=OnStableScroll;
                        var oldSize=cachedPage.AppWindow.Size;
                        cachedPage.AppWindow.Resize(new Windows.Graphics.SizeInt32(Math.Max(720,oldSize.Width-450),oldSize.Height));
                        await Task.Delay(1200);
                        view.SizeChanged-=OnWidthChanged;view.ViewChanged-=OnStableScroll;
                        if(cacheEnabled&&!restored)throw new InvalidOperationException("Active resize failed to invalidate cache");
                        if(!cacheEnabled&&restored)throw new InvalidOperationException("Baseline unexpectedly restored");
                        double resizedOffset=view.VerticalOffset,resizedExtent=view.ExtentHeight;
                        int identical=repeater!=null?Enumerable.Range(0,originalElements.Length).Count(i=>ReferenceEquals(originalElements[i],repeater.TryGetElement(i))):
                            (view.Content is StackPanel current?originalElements.Zip(current.Children,(a,b)=>ReferenceEquals(a,b)).Count(equal=>equal):0);
                        bool focusPreserved=ReferenceEquals(Microsoft.UI.Xaml.Input.FocusManager.GetFocusedElement(view.XamlRoot),focused);
                        Sample("resize before deep link");
                        if(preserveControls&&cacheEnabled&&(identical!=originalElements.Length||!focusPreserved))throw new InvalidOperationException("Resize did not preserve item identity or focus: "+identical+"/"+originalElements.Length+" focus="+focusPreserved);
                        if(cacheEnabled&&Math.Abs(resizedOffset-Math.Min(offsetBefore,view.ScrollableHeight))>1)throw new InvalidOperationException("Resize fallback lost scroll offset");
                        if(preserveControls){if(!cachedPage.BringEdgeViewportFeatureProbe("右侧向内滑动",view))throw new InvalidOperationException("Live feature missing");}else cachedPage.ShowFeature("右侧向内滑动");await Task.Delay(500);
                        if(!cachedPage.CheckEdgeFeatureAnchor("右侧向内滑动",view))throw new InvalidOperationException("Resized deep link unavailable");
                        results.Add(new{Cycle="live resize",Restored=restored,WidthBefore=initialWidth,WidthAfter=view.ActualWidth,Extent=resizedExtent,OffsetBefore=offsetBefore,FallbackOffset=fallbackOffset,OffsetAfter=resizedOffset,Identical=identical,FocusPreserved=focusPreserved,FocusControl=focused.GetType().Name,AnchorVerified=true});
                        Sample("live resize");
                        // Drop diagnostic strong references before the closed-window memory sample.
                        focused=null;originalElements=Array.Empty<UIElement>();
                    }
                    else if(cycle==1){
                        if(prepared.Hit&&Math.Abs(view.ExtentHeight-originalExtent)>1)throw new InvalidOperationException("Matching cache changed extent");
                        view.ChangeView(null,view.ScrollableHeight*.75,null,true);await Task.Delay(350);
                        if(prepared.Hit&&Math.Abs(view.ExtentHeight-originalExtent)>1)throw new InvalidOperationException("Matching cache changed extent on scroll");
                        double offsetBefore=view.VerticalOffset;cachedPage.RestoreEdgeViewportProbe(view,repeater);repeater=null;
                        await Task.Delay(350);
                        results.Add(new{Cycle="restore",Extent=view.ExtentHeight,OriginalExtent=originalExtent,OffsetBefore=offsetBefore,OffsetAfter=view.VerticalOffset,Heights=cachedPage.CaptureEdgeItemHeights()});
                        cachedPage.ShowFeature("右侧向内滑动");await Task.Delay(500);
                        if(!cachedPage.CheckEdgeFeatureAnchor("右侧向内滑动",view))throw new InvalidOperationException("Restored deep link anchor unavailable");
                        var oldSize=cachedPage.AppWindow.Size;
                        cachedPage.AppWindow.Resize(new Windows.Graphics.SizeInt32(Math.Max(720,oldSize.Width-250),oldSize.Height));await Task.Delay(350);
                        results.Add(new{Cycle="restored resize",Extent=view.ExtentHeight,Width=cachedPage.AppWindow.Size.Width});
                    }
                    action.Kind=priorKind;
                    await cachedPage.CheckSystemCloseAsync();cachedPage=null!;page=null;view=null!;repeater=null;prepared=default;
                    await Task.Delay(2000);Sample("closed cycle "+cycle);
                }
                File.WriteAllText(file,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Scenario="EdgeCache",CacheEnabled=cacheEnabled,PreserveControls=preserveControls,Samples=samples,Results=results}));return;
            }
            if(args.Contains("--active-memory-edge-viewport")){
                page=new SettingsWindow(store,()=>{},()=>{});Ui.Present(page);page.Activate();
                var viewportPage=(SettingsWindow)page;await Task.Delay(1000);Sample("basic");
                var probe=new VisualRetentionProbe();
                bool virtualized=args.Contains("--active-memory-virtual-edge");
                bool segmented=args.Contains("--active-memory-segmented-edge");string heightPath=Path.Combine(AppContext.BaseDirectory,"edge-layout-heights.json");double[]? calibrated=args.Contains("--active-memory-calibrated-edge")?System.Text.Json.JsonSerializer.Deserialize<double[]>(File.ReadAllText(heightPath)):null;var prepared=viewportPage.PrepareEdgeViewportProbe(virtualized,segmented,calibrated);
                var view=prepared.View;var repeater=prepared.Repeater;int count=prepared.Count,headerCount=prepared.HeaderCount;
                var visits=new System.Collections.Generic.List<object>();
                var timer=System.Diagnostics.Stopwatch.StartNew();
                viewportPage.ShowPageForCapture(4,1);((FrameworkElement)viewportPage.Content).UpdateLayout();timer.Stop();
                async Task Observe(string stage,double elapsed){
                    await Task.Delay(750);
                    Sample(stage);probe.Capture(stage,(DependencyObject)viewportPage.Content);
                    visits.Add(new{Stage=stage,Milliseconds=elapsed,Offset=view.VerticalOffset,Extent=view.ExtentHeight,Viewport=view.ViewportHeight,Realized=repeater==null?count:headerCount+Enumerable.Range(0,count-headerCount).Count(i=>repeater.TryGetElement(i)!=null)});
                }
                await Observe("edge first",timer.Elapsed.TotalMilliseconds);if(!virtualized)File.WriteAllText(heightPath,System.Text.Json.JsonSerializer.Serialize(viewportPage.CaptureEdgeItemHeights()));
                if(view.ScrollableHeight<=0)throw new InvalidOperationException("Edge viewport did not scroll");
                // Exercise actual scroll viewport, including variable-height extent estimation.
                foreach(double fraction in new[]{.25,.5,.75,1d,0d}){
                    timer.Restart();
                    view.ChangeView(null,view.ScrollableHeight*fraction,null,true);
                    ((FrameworkElement)viewportPage.Content).UpdateLayout();timer.Stop();
                    await Observe("scroll "+fraction,timer.Elapsed.TotalMilliseconds);
                }
                if(view.VerticalOffset>1)throw new InvalidOperationException("Edge viewport did not return to top");
                var scrollFrames=new System.Collections.Generic.List<object>();
                if(args.Contains("--active-memory-edge-scroll-frames")){
                    // Return to top then advance in 120-DIP steps; measure synchronous
                    // layout cost and actual offsets, not physical gesture frame rate.
                    double maximum=view.ScrollableHeight;
                    for(double offset=120;offset<maximum+120;offset+=120){
                        double request=Math.Min(offset,maximum);
                        timer.Restart();view.ChangeView(null,request,null,true);
                        ((FrameworkElement)viewportPage.Content).UpdateLayout();timer.Stop();
                        scrollFrames.Add(new{Requested=request,Actual=view.VerticalOffset,Extent=view.ExtentHeight,Milliseconds=timer.Elapsed.TotalMilliseconds});
                        await Task.Delay(60);
                    }
                    view.ChangeView(null,0,null,true);await Task.Delay(300);
                }

                // Compare realized end item after an exact native bring-into-view.
                if(repeater!=null){
                    var last=repeater.GetOrCreateElement(count-headerCount-1) as FrameworkElement??throw new InvalidOperationException("Last edge control unavailable");
                    last.StartBringIntoView(new BringIntoViewOptions{AnimationDesired=false});
                    await Observe("last control",0);
                    if(!last.IsLoaded)throw new InvalidOperationException("Last edge control not realized");
                }
                await viewportPage.CheckSystemCloseAsync();viewportPage=null!;page=null;view=null!;repeater=null;prepared=default;
                await Task.Delay(5000);Sample("closed");
                File.WriteAllText(file,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Scenario="EdgeViewport",Virtualized=virtualized,Segmented=segmented,Count=count,HeaderCount=headerCount,Samples=samples,Visits=visits,ScrollFrames=scrollFrames,Trees=probe.Rows}));return;
            }
            if(args.Contains("--active-memory-category-check")){
                page=new SettingsWindow(store,()=>{},()=>{});Ui.Present(page);page.Activate();
                var categoryPage=(SettingsWindow)page;
                var visualProbe=args.Contains("--active-memory-visual-retention")?new VisualRetentionProbe():null;
                await Task.Delay(1000);categoryPage.CheckUnvisitedCategoryControls();Sample("basic");visualProbe?.Capture("basic",(DependencyObject)categoryPage.Content);
                var timing=new System.Collections.Generic.List<object>();
                async Task Visit(int category,int tab,string pass){
                    var timer=System.Diagnostics.Stopwatch.StartNew();
                    categoryPage.ShowPageForCapture(category,tab);
                    ((FrameworkElement)categoryPage.Content).UpdateLayout();
                    timer.Stop();
                    timing.Add(new{Category=category,Tab=tab,Pass=pass,Milliseconds=timer.Elapsed.TotalMilliseconds});
                    await Task.Delay(750);Sample(pass+" "+category+"/"+tab);visualProbe?.Capture(pass+" "+category+"/"+tab,(DependencyObject)categoryPage.Content);
                }
                foreach(int category in new[]{1,3,4,2,5,7,8,9,10,11})await Visit(category,0,"first");categoryPage.CheckSecondaryCategoryControls(false);
                foreach(int category in new[]{1,3,4,2,5})await Visit(category,1,"second");categoryPage.CheckSecondaryCategoryControls(true);
                foreach(int category in new[]{1,3,4})await Visit(category,0,"return");
                categoryPage.CheckLazyNavigation();
                if(args.Contains("--active-memory-compatibility-check"))File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"compatibility-memory.json"),System.Text.Json.JsonSerializer.Serialize(categoryPage.CheckCompatibilityAllocation()));
                                var beforeFields=visualProbe==null?null:VisualRetentionProbe.Fields(categoryPage);
                var retiredWindow=new WeakReference<Window>(categoryPage);
                await categoryPage.CheckSystemCloseAsync();
                var afterFields=visualProbe==null?null:VisualRetentionProbe.Fields(categoryPage);
                categoryPage=null!;page=null;
                await Task.Delay(5000);Sample("closed");
                if(visualProbe!=null){
                    var alive5=visualProbe.Alive("closed 5s");
                    await Task.Delay(10000);Sample("closed 15s");
                    File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"visual-retention.json"),System.Text.Json.JsonSerializer.Serialize(new{BeforeFields=beforeFields,AfterFields=afterFields,WindowAlive=retiredWindow.TryGetTarget(out _),Trees=visualProbe.Rows,After5=alive5,After15=visualProbe.Alive("closed 15s")}));
                }
                File.WriteAllText(file,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Scenario="Categories",Samples=samples,Timing=timing}));return;
            }
            if(args.Contains("--active-memory-retention-check")){
                var retired=new System.Collections.Generic.List<(WeakReference<Window> Window, WeakReference<object> Root)>();
                var observations=new System.Collections.Generic.List<object>();
                void Remember(Window window){
                    retired.Add((new(window),new(window.Content!)));
                }
                void Observe(string stage){
                    observations.Add(new{Stage=stage,SettingsChanged=store.DebugChangedSubscribers,SettingsReplaced=store.DebugReplacedSubscribers,
                        Playback=system.DebugPlaybackSubscribers,State=system.DebugStateSubscribers,
                        Targets=store.DebugChangedTargets,OverlayHandles=Ui.OverlayHandles.Count,RetiredOutsideCallbacks=OutsideInteractionMonitor.DebugRetiredCallbacks,
                        RetiredWindows=retired.Count,LiveWindows=retired.Count(x=>x.Window.TryGetTarget(out _)),LiveRoots=retired.Count(x=>x.Root.TryGetTarget(out _)),
                        Gen0=GC.CollectionCount(0),Gen1=GC.CollectionCount(1),Gen2=GC.CollectionCount(2)});
                    Sample(stage);
                }
                var baseline=(store.DebugChangedSubscribers,store.DebugReplacedSubscribers,system.DebugPlaybackSubscribers,system.DebugStateSubscribers,Ui.OverlayHandles.Count);
                void CheckRetired(){
                    if(baseline!=(store.DebugChangedSubscribers,store.DebugReplacedSubscribers,system.DebugPlaybackSubscribers,system.DebugStateSubscribers,Ui.OverlayHandles.Count))
                        throw new InvalidOperationException("Panel external subscription or overlay registration was not retired");
                    if(OutsideInteractionMonitor.DebugRetiredCallbacks!=0)throw new InvalidOperationException("Retired outside monitor retained a panel callback");
                }
                Observe("before cycles");
                for(int cycle=1;cycle<=5;cycle++){
                    if(scenario=="Settings"){
                        page=new SettingsWindow(store,()=>{},()=>{});Ui.Present(page);page.Activate();await Task.Delay(400);
                        ((SettingsWindow)page).CheckUnvisitedCategoryControls();((SettingsWindow)page).CheckLazyNavigation();
                    }else if(scenario=="Center"){
                        center=MakeCenter();page=center;center.ShowPanel(ball.Center);await Task.Delay(400);
                    }else throw new InvalidOperationException("Retention check requires Settings or Center");
                    await Task.Delay(800);Observe("shown "+cycle);
                    Remember(page);
                    if(scenario=="Settings"){await ((SettingsWindow)page).CheckSystemCloseAsync();page=null;}
                    else{
                        center!.HidePanel();page=null;await Task.Delay(650);
                        for(int n=0;n<50&&center!=null;n++){ReleaseIdlePanels();if(center!=null)await Task.Delay(100);}
                        if(center!=null)throw new InvalidOperationException("Center retirement incomplete");
                    }
                    await Task.Delay(600);Observe("closed "+cycle);CheckRetired();
                }
                await Task.Delay(5000);Observe("final idle");CheckRetired();
                File.WriteAllText(file,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Scenario=scenario,Samples=samples,Observations=observations}));return;
            }
#endif
            if(scenario!="Center"&&args.Contains("--active-memory-preview-cycles")){
                NavigationView? reusedNavigation=null;
                int cycleLimit=args.Contains("--active-memory-navigation-close-check")?3:8;
                for(int cycle=1;cycle<=cycleLimit;cycle++){
                    page=scenario=="Settings"?new SettingsWindow(store,()=>{},()=>{}):new Window{Content=new Grid()};
                    if(scenario!="Settings"&&args.Contains("--active-memory-backdrop-cycles")){
                        page!.SystemBackdrop=new PanelBackdrop(store,"Settings");
                    }
                    if(scenario!="Settings"&&args.Contains("--active-memory-shell-cycles")){
                        bool title=!args.Contains("--active-memory-nav-only"),navEnabled=!args.Contains("--active-memory-title-only");
                        var shell=new Grid();
                        if(title){
                            Ui.SetAppIcon(page!);
                            var titleBar=new Grid{Height=32,VerticalAlignment=VerticalAlignment.Top};titleBar.Children.Add(Ui.Text("TouchToys",12));shell.Children.Add(titleBar);
                            page!.Content=shell;page.ExtendsContentIntoTitleBar=true;page.SetTitleBar(titleBar);
                        }
                        if(navEnabled&&args.Contains("--active-memory-list-nav")){
                            var grid=new Grid{Margin=new Thickness(0,title?32:0,0,0)};grid.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(200)});grid.ColumnDefinitions.Add(new ColumnDefinition());
                            var pane=new StackPanel();pane.Children.Add(Ui.Button("☰",()=>{}));
                            var list=new ListView{SelectionMode=ListViewSelectionMode.Single,IsItemClickEnabled=true};
                            for(int j=0;j<11;j++) {var item=new StackPanel{Orientation=Orientation.Horizontal,Spacing=12};item.Children.Add(new FontIcon{Glyph="\uE713"});item.Children.Add(Ui.Text("Page "+j,14));list.Items.Add(item);}
                            list.SelectedIndex=0;pane.Children.Add(list);grid.Children.Add(pane);var body=new StackPanel();Grid.SetColumn(body,1);grid.Children.Add(body);shell.Children.Add(grid);
                        }else if(navEnabled){
                            var nav=reusedNavigation??new NavigationView{Margin=new Thickness(0,title?32:0,0,0),PaneDisplayMode=NavigationViewPaneDisplayMode.Left,IsSettingsVisible=false,IsBackButtonVisible=NavigationViewBackButtonVisible.Collapsed,OpenPaneLength=200};
                            if(nav.MenuItems.Count==0)for(int j=0;j<11;j++)nav.MenuItems.Add(new NavigationViewItem{Content="Page "+j,Icon=new FontIcon{Glyph="\uE713"}});
                            if(args.Contains("--active-memory-reuse-nav"))reusedNavigation=nav;
                            nav.Content=new StackPanel();shell.Children.Add(nav);
                        }
                        if(!title)page!.Content=shell;
                    }
                    bool captureEnabled=scenario=="Settings"&&!args.Contains("--active-memory-no-preview-cycles");if(captureEnabled)WindowPreview.RegisterSettings(page);Ui.Present(page);page.Activate();
                    await Task.Delay(400);
                    if(page is SettingsWindow navigationWindow&&args.Contains("--active-memory-navigation-close-check")){navigationWindow.CheckUnvisitedCategoryControls();navigationWindow.CheckLazyNavigation();}
                    for(int capture=1;capture<=8&&captureEnabled;capture++){
                        var snapshot=await WindowPreview.LoadAsync(Ui.Handle(page),System.Threading.CancellationToken.None);
                        if(snapshot==null)throw new InvalidOperationException("Settings preview missing");
                    }
                    await Task.Delay(600);Sample("visible "+cycle);
                    if(page is SettingsWindow settingsFixture){if(args.Contains("--active-memory-navigation-close-check"))await settingsFixture.CheckSystemCloseAsync();else settingsFixture.Close();}else{Ui.ReleaseTitleBar(page);if(reusedNavigation!=null&&page.Content is Grid owner){reusedNavigation.Content=null;owner.Children.Remove(reusedNavigation);}page.SystemBackdrop=null;page.Content=null;page.Close();}page=null;
                    await Task.Delay(500);
                    if(WindowPreview.HasSettingsCaptureReference)throw new InvalidOperationException("Closed settings preview retained");
                    Sample("closed "+cycle);
                }
                await Task.Delay(5000);Sample("final idle");
                File.WriteAllText(file,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Scenario=scenario,Samples=samples}));return;
            }
            var clock=System.Diagnostics.Stopwatch.StartNew();
            if(scenario=="Center"){
#if DEBUG
                if(args.Contains("--active-memory-existing-fixture")&&startupMemoryRows!=null)PanelShadow.DebugCompactRasterOverride=args.Contains("--active-memory-full-shadow")?false:null;
                if(startupMemoryRows!=null){ControlCenterWindow.DebugMemorySample=stage=>StartupMemorySample(stage);PanelShadow.DebugMemorySample=stage=>StartupMemorySample(stage);}
#endif
                StartupMemorySample("center before service and window");
#if DEBUG
                ControlCenterWindow.DebugMinimalSliderTemplate=args.Contains("--center-minimal-slider-template");
#endif
                center=MakeCenter();
#if DEBUG
                foreach(string argument in args.Where(x=>x.StartsWith("--center-omit-region=",StringComparison.Ordinal)))center.DebugOmitVisualRegion(argument.Substring("--center-omit-region=".Length));
#endif
                StartupMemorySample("center constructed");center.ShowPanel(ball.Center);StartupMemorySample("center show returned");page=center;}
            else if(scenario=="Settings"){page=new SettingsWindow(store,()=>{},()=>{});if(args.Contains("--active-memory-preview"))WindowPreview.RegisterSettings(page);Ui.Present(page);page.Activate();}
            else{page=new Window{Content=new Grid()};Ui.Present(page);page.Activate();}
            long show=clock.ElapsedMilliseconds;
            await Task.Delay(1000);
            if(!Win32.IsWindowVisible(Ui.Handle(page)))throw new InvalidOperationException("Window did not become visible");
            Sample("visible 1s");if(scenario=="Settings"&&args.Contains("--active-memory-preview")){var preview=await WindowPreview.LoadAsync(Ui.Handle(page),System.Threading.CancellationToken.None);if(preview==null)throw new InvalidOperationException("Settings preview missing");}await Task.Delay(4000);Sample("visible 5s");
#if DEBUG
            if(page is ControlCenterWindow visualCenter&&args.Contains("--active-memory-center-visual-tree"))File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"center-visual-tree.json"),System.Text.Json.JsonSerializer.Serialize(visualCenter.DebugVisualTreeSnapshot("visible 5s")));
            if(page is ControlCenterWindow sliderCenter&&args.Contains("--center-slider-semantics-check"))sliderCenter.DebugCheckSliderSemantics();
#endif
#if DEBUG
            if(scenario=="Center"&&startupMemoryRows!=null){StartupMemorySample("center visible 5s");ControlCenterWindow.DebugMemorySample=null;PanelShadow.DebugMemorySample=null;File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"center-memory-trace.json"),System.Text.Json.JsonSerializer.Serialize(startupMemoryRows));}
#endif
#if DEBUG
            if(page is SettingsWindow bindingPage&&args.Contains("--active-memory-binding-retention")){
                var rows=await bindingPage.CheckSwitchBindingRetentionAsync();Sample("rebuilt 16 times");
                File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"switch-binding-retention.json"),System.Text.Json.JsonSerializer.Serialize(rows));
            }
            if(page is SettingsWindow importPage&&args.Contains("--active-memory-import-check")){
                bool eager=args.Contains("--active-memory-eager-import-probe");
                importPage.CheckLazyImport(eager);await Task.Delay(5000);Sample("imported 5s");
                if(!eager)importPage.CheckVisitedImport();
            }
#endif
            if(page is SettingsWindow settingsPage&&args.Contains("--active-memory-navigation-check")){settingsPage.CheckUnvisitedCategoryControls();settingsPage.CheckLazyNavigation();}
#if DEBUG
            if(scenario=="Center"&&args.Contains("--shadow-dib-parity-check"))PanelShadow.CheckDibRasters();
#endif
#if DEBUG
            if(page is ControlCenterWindow openingCenterPage&&args.Contains("--active-memory-opening-snapshot-check")){
                if(systemInitialization==null)throw new InvalidOperationException("Missing initialization task");
                await systemInitialization;
                int first=system.DebugFullSnapshotReads;
                openingCenterPage.HidePanel();await Task.Delay(700);
                if(openingCenterPage.IsOpen)throw new InvalidOperationException("First open did not hide");
                openingCenterPage.ShowPanel(ball.Center);await Task.Delay(1500);
                int second=system.DebugFullSnapshotReads;
                if(first!=1||second!=2)throw new InvalidOperationException($"Unexpected opening reads: {first}/{second}");
                // This is the isolated fixture, not the installed host. Retiring the
                // window must not treat an already running service as a fresh snapshot.
                openingCenterPage.HidePanel();await Task.Delay(700);
                for(int i=0;i<50&&center!=null;i++){ReleaseIdlePanels();if(center!=null)await Task.Delay(100);}
                if(center!=null)throw new InvalidOperationException("Opening fixture did not retire");
                center=MakeCenter();page=center;center.ShowPanel(ball.Center);await Task.Delay(1500);
                int existing=system.DebugFullSnapshotReads;
                if(existing!=3)throw new InvalidOperationException($"Existing service skipped refresh: {existing}");
                center.HidePanel();await Task.Delay(700);
                for(int i=0;i<50&&center!=null;i++){ReleaseIdlePanels();if(center!=null)await Task.Delay(100);}
                if(center!=null)throw new InvalidOperationException("Existing-service window did not retire");
                bool retired=false;for(int i=0;i<50;i++){if(system.TryDisposeIdle()){retired=true;break;}await Task.Delay(100);}
                if(!retired)throw new InvalidOperationException("Existing service did not retire");
                system=new SystemControl();system.Notice+=SystemNotice;systemInitialization=null;
                center=MakeCenter();page=center;
                await systemInitialization!;await Task.Delay(1200);
                int beforeDelayed=system.DebugFullSnapshotReads;
                center.ShowPanel(ball.Center);await Task.Delay(1500);
                int delayed=system.DebugFullSnapshotReads;
                if(beforeDelayed!=1||delayed!=2)throw new InvalidOperationException($"Delayed opening skipped fresh read: {beforeDelayed}/{delayed}");
                File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"center-opening-snapshot.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",First=first,Second=second,ExistingService=existing,BeforeDelayed=beforeDelayed,Delayed=delayed}));
            }
#endif
            if(page is ControlCenterWindow centerPage&&args.Contains("--active-memory-power-check"))await centerPage.CheckLazyPowerMenuAsync();
            if(scenario=="Center"){center!.HidePanel();await Task.Delay(650);for(int i=0;i<50&&center!=null;i++){ReleaseIdlePanels();if(center!=null)await Task.Delay(100);}if(center!=null)throw new InvalidOperationException("Center did not close");page=null;}
            else{Ui.ReleaseTitleBar(page);page.Close();page=null;}
            await Task.Delay(5000);Sample("closed 5s");
            File.WriteAllText(file,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Scenario=scenario,ShowReturnMs=show,Samples=samples}));
        }catch(Exception e){Environment.ExitCode=1;File.WriteAllText(file,System.Text.Json.JsonSerializer.Serialize(new{Result="FAIL",Scenario=scenario,Error=e.ToString(),Samples=samples}));}
        finally{if(page!=null&&scenario!="Center")page.Close();Shutdown();}
    }
    private async Task HostMemoryCheckAsync()
    {
        var samples=new System.Collections.Generic.List<object>();
        string output=Path.Combine(AppContext.BaseDirectory,"host-memory-check.json");
        bool reuseOverview=Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--host-memory-reuse-overview");
        void Sample(string stage,int iteration=0){
            using var p=System.Diagnostics.Process.GetCurrentProcess();var gc=GC.GetGCMemoryInfo();
            samples.Add(new{Stage=stage,Iteration=iteration,PrivateBytes=p.PrivateMemorySize64,WorkingSet=p.WorkingSet64,ManagedBytes=GC.GetTotalMemory(false),GCCommitted=gc.TotalCommittedBytes,Handles=p.HandleCount,Threads=p.Threads.Count,GDI=GetGuiResources(p.Handle,0),USER=GetGuiResources(p.Handle,1)});
            File.WriteAllText(output,System.Text.Json.JsonSerializer.Serialize(new{Result="RUNNING",Samples=samples}));
        }
        try{
            ball.SetVisible(false);store.Value.ShowSystemStatusBadge=false;
            await Task.Delay(1500);Sample("startup");
            if(Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--host-memory-service-check")){
                for(int i=1;i<=10;i++){
                    systemInitialization=system.InitializeAsync();await systemInitialization;await Task.Delay(400);
                    bool retired=false;for(int tries=0;tries<40;tries++){if(system.TryDisposeIdle()){retired=true;break;}await Task.Delay(100);}if(!retired)throw new InvalidOperationException("SystemControl still busy");
                    // Use the same retirement and reconstruction path as normal idle cleanup.
                    system=new SystemControl();system.Notice+=SystemNotice;systemInitialization=null;
                    await Task.Delay(400);Sample("SystemControl",i);
                }
                await Task.Delay(5000);Sample("final idle");
                File.WriteAllText(output,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Samples=samples,Limitations="Isolated service initialization and disposal, no panel or external input."}));return;
            }
            foreach(string kind in new[]{"Stage","Overview","ControlCenter"}){
                for(int i=1;i<=10;i++){
                    if(kind=="ControlCenter"){
                        center??=MakeCenter();center.ShowPanel(ball.Center);await Task.Delay(700);center.HidePanel();
                    }else{
                        var panel=kind=="Stage"?(switcher??=MakeSwitcher(false)):(overview??=MakeSwitcher(true));
                        panel.Show(ball.Center);await Task.Delay(700);panel.Hide();
                    }
                    await Task.Delay(600);
                    bool keep=reuseOverview&&kind=="Overview";
                    for(int tries=0;tries<40;tries++){
                        if(keep){if(overview?.CanReleaseResources==true)break;}
                        else{ReleaseIdlePanels();if(center==null&&switcher==null&&overview==null)break;}
                        await Task.Delay(100);
                    }
                    if(keep?overview?.CanReleaseResources!=true:center!=null||switcher!=null||overview!=null)throw new InvalidOperationException("Panel did not release: "+kind);
                    Sample(kind,i);
                }
                if(reuseOverview&&kind=="Overview")ReleaseIdlePanels();
                await Task.Delay(5000);Sample(kind+" idle");
            }
            await Task.Delay(10000);Sample("final idle");
            File.WriteAllText(output,System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",ReuseOverview=reuseOverview,Samples=samples,Limitations="Isolated smoke state, live panel show/hide/close, no external input or forced GC; SystemControl reused across panel cycles."}));
        }catch(Exception error){Environment.ExitCode=1;Log(error);File.WriteAllText(output,System.Text.Json.JsonSerializer.Serialize(new{Result="FAIL",Error=error.ToString(),Samples=samples}));}
        finally{Shutdown();}
    }
    private async Task PanelRetentionCheckAsync()
    {
        var references=new System.Collections.Generic.Dictionary<string,System.Collections.Generic.List<WeakReference<Window>>>();
        var samples=new System.Collections.Generic.List<object>();
        void Sample(string stage){using var process=System.Diagnostics.Process.GetCurrentProcess();var alive=new System.Collections.Generic.Dictionary<string,int>();foreach(var pair in references){int count=0;foreach(var reference in pair.Value)if(reference.TryGetTarget(out _))count++;alive[pair.Key]=count;}samples.Add(new{Stage=stage,Alive=alive,PrivateBytes=process.PrivateMemorySize64,ManagedBytes=GC.GetTotalMemory(false),Gen2Collections=GC.CollectionCount(2),GDI=GetGuiResources(process.Handle,0),USER=GetGuiResources(process.Handle,1)});}
        try{
            foreach(string kind in new[]{"Empty","ControlCenter","Stage","Overview","Hint","Scanner"}){
                references[kind]=new();
                for(int i=0;i<20;i++){
                    Window? window=kind switch{"ControlCenter"=>new ControlCenterWindow(store,system),"Stage"=>new StageSwitcherWindow(false,store),"Overview"=>new StageSwitcherWindow(true,store),"Hint"=>new RectangleHintWindow(),"Scanner"=>new QrScannerWindow(),_=>new Window{Content=new Grid()}};
                    references[kind].Add(new(window));
                    if(window is RectangleHintWindow hint)hint.Dispose();else{Ui.ReleaseTitleBar(window);window.Close();}
                    window=null;await Task.Delay(100);
                }
                Sample(kind+" closed");
            }
            await Task.Delay(5000);Sample("idle 5 seconds");
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"panel-retention-check.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="COMPLETED",Samples=samples,Limitations="Construction/close only; no camera or external input; no forced GC. Alive counts identify candidates, not a leak proof without collection history and lifetime analysis."},new System.Text.Json.JsonSerializerOptions{WriteIndented=true}));
        }catch(Exception error){Environment.ExitCode=1;Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"panel-retention-check.json"),error.ToString());}finally{Shutdown();}
    }
    private async Task DynamicReleaseCheckAsync()
    {
        var checks=new System.Collections.Generic.List<string>();
        try{
            for(int i=0;i<5;i++){
                store.Value.Gamepad.Enabled=true;SyncGamepad();if(gamepad==null)throw new InvalidOperationException("Gamepad create");
                store.Value.Gamepad.Enabled=false;SyncGamepad();if(gamepad!=null)throw new InvalidOperationException("Gamepad release");
                var wheel=EnsureDial();wheel.SelectedTool=1;wheel.Toggle();wheel.Toggle();await Task.Delay(100);
                if(dial!=null)throw new InvalidOperationException("Dial release");
                if(EnsureDial().SelectedTool!=1)throw new InvalidOperationException("Dial selection restore");
            }
            checks.Add("Five gamepad/Dial disposal and recreation cycles; selected tool retained");
            var rapid=EnsureDial();rapid.Toggle();rapid.Toggle();rapid.Toggle();await Task.Delay(100);
            if(!ReferenceEquals(dial,rapid)||!rapid.IsVisible)throw new InvalidOperationException("Rapid reopen disposed visible Dial");
            rapid.Toggle();await Task.Delay(100);checks.Add("Rapid Dial reopen remains alive");
            for(int i=0;i<2;i++)await ball.CheckMaskAsync();checks.Add("Mask native window recreation");
            using var hint=new CenterHint();hint.Show(new GestureAction{Label="资源释放验证"},ball.Center);hint.Hide();hint.ReleaseIdle();
            if(hint.HasWindow)throw new InvalidOperationException("Hint release");
            hint.Show(new GestureAction{Label="再次显示"},ball.Center,.2);
            center=MakeCenter();center.ShowPanel(ball.Center);await Task.Delay(500);ReleaseIdlePanels();
            if(center==null)throw new InvalidOperationException("Visible panel released");
            center.HidePanel();await Task.Delay(700);
            for(int i=0;i<65;i++)await Task.Delay(1000);
            if(center!=null||hint.HasWindow)throw new InvalidOperationException("Idle timeout retained panel/hint");
            checks.Add("Real 30-second hint and 60-second hidden panel timers release windows; visible panel retained");
            center=MakeCenter();center.ShowPanel(ball.Center);await Task.Delay(500);center.HidePanel();await Task.Delay(700);
            for(int i=0;i<50&&!center.CanReleaseResources;i++)await Task.Delay(100);
            ReleaseIdlePanels();if(center!=null)throw new InvalidOperationException("Reopened panel release");
            checks.Add("Control center recreates and closes after idle disposal");
            switcher=MakeSwitcher(false);overview=MakeSwitcher(true);ReleaseIdlePanels();
            if(switcher!=null||overview!=null)throw new InvalidOperationException("Hidden task panels retained");
            checks.Add("Hidden side and overview task windows released");
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"dynamic-release-check.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Checks=checks,Limitations="Isolated smoke configuration; no external keyboard input; does not measure physical touch or memory target."},new System.Text.Json.JsonSerializerOptions{WriteIndented=true}));
        }catch(Exception error){Environment.ExitCode=1;Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"dynamic-release-check.json"),error.ToString());}finally{Shutdown();}
    }
    private async Task ResourceWakeCheckAsync()
    {
        var measurements=new System.Collections.Generic.List<object>();
        try{
            systemInitialization=system.InitializeAsync();await systemInitialization;
            ball.SetVisible(false);ark?.SetSuppressed(true);
            for(int i=0;i<21;i++){
                var rendered=new TaskCompletionSource<bool>();var watch=System.Diagnostics.Stopwatch.StartNew();
                void Rendering(object? sender,object args)=>rendered.TrySetResult(true);
                Microsoft.UI.Xaml.Media.CompositionTarget.Rendering+=Rendering;
                try{center??=MakeCenter();center.ShowPanel(ball.Center);await rendered.Task.WaitAsync(TimeSpan.FromSeconds(5));measurements.Add(new{Iteration=i,FirstRenderCallbackMilliseconds=watch.Elapsed.TotalMilliseconds});}
                finally{Microsoft.UI.Xaml.Media.CompositionTarget.Rendering-=Rendering;}
                await Task.Delay(350);center.HidePanel();await Task.Delay(400);center.CheckIdleTimers();
            }
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"resource-wake-check.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Measurements=measurements,HiddenTimersStopped=true,Limitations="First CompositionTarget.Rendering callback includes initial construction on iteration zero. Not DWM presentation/photon latency; isolated config, no external key input."},new System.Text.Json.JsonSerializerOptions{WriteIndented=true}));
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"resource-wake-check.json"),error.ToString());}finally{Shutdown();}
    }
    private async Task MouseGripCheckAsync()
    {
        try{
            var fixtureStore=new SettingsStore(Path.Combine(AppContext.BaseDirectory,"mouse-grip-state"));fixtureStore.RestoreDefaults();
            var events=new System.Collections.Generic.List<Core.PadEvent>();
            foreach(bool right in new[]{false,true}){using var fixture=new MouseJoystickWindow(fixtureStore,right,events.Add);await fixture.CheckAsync();await fixture.CheckGripAsync();}
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"mouse-grip-check.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Cases="Both joysticks: existing movement/two-finger edit; grip movement and persisted position; input release; shake toggle off/on; hide stops timers. Input recorder only.",Events=events.Count}));
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"mouse-grip-check.json"),error.ToString());}finally{Shutdown();}
    }
    [System.Runtime.InteropServices.DllImport("user32")]private static extern uint GetGuiResources(nint process,uint flags);
    private async Task IconResourceCheckAsync()
    {
        var rows=new System.Collections.Generic.List<object>();
        void Sample(string stage){using var process=System.Diagnostics.Process.GetCurrentProcess();rows.Add(new{Stage=stage,Gdi=GetGuiResources(process.Handle,0),User=GetGuiResources(process.Handle,1),PrivateBytes=process.PrivateMemorySize64});}
        try{
            foreach(bool withIcon in new[]{false,true}){Sample(withIcon?"icon start":"control start");for(int i=0;i<25;i++){var window=new Window{Content=new Grid()};if(withIcon)Ui.SetAppIcon(window);window.Close();await Task.Delay(30);}await Task.Delay(500);Sample(withIcon?"icon end":"control end");}
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"icon-resource-check.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Rows=rows,Limitations="25 empty WinUI windows with/without SetIcon; no forced GC. Investigation only, not a memory improvement claim."},new System.Text.Json.JsonSerializerOptions{WriteIndented=true}));
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"icon-resource-check.json"),error.ToString());}finally{Shutdown();}
    }
    private async Task ResourceStudyAsync()
    {
        bool quick=Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--resource-quick");string resourcePrefix=quick?"resource-quick":"resource-study";
        var watch=System.Diagnostics.Stopwatch.StartNew();var stages=new System.Collections.Generic.List<object>();var timings=new System.Collections.Generic.List<double>();SettingsWindow? page=null;
        var windows=new System.Collections.Generic.List<WeakReference<SettingsWindow>>();
        void Stage(string name){int alive=0;foreach(var reference in windows)if(reference.TryGetTarget(out _))alive++;var value=new{Stage=name,Seconds=watch.Elapsed.TotalSeconds,At=DateTimeOffset.Now,ManagedBytes=GC.GetTotalMemory(false),AllocatedBytes=GC.GetTotalAllocatedBytes(false),Gen0Collections=GC.CollectionCount(0),Gen1Collections=GC.CollectionCount(1),Gen2Collections=GC.CollectionCount(2),SettingsCreated=windows.Count,SettingsAlive=alive};stages.Add(value);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,resourcePrefix+"-stage.json"),System.Text.Json.JsonSerializer.Serialize(value));}
        async Task CheckedDelay(int milliseconds){while(milliseconds>0){int slice=Math.Min(1000,milliseconds);var before=DateTimeOffset.UtcNow;await Task.Delay(slice);if((DateTimeOffset.UtcNow-before).TotalMilliseconds>slice+10000)throw new InvalidOperationException("Resource study interrupted: sampling continuity lost");milliseconds-=slice;}}
        try{
            Stage("startup");systemInitialization=system.InitializeAsync();await systemInitialization;
            await CheckedDelay(quick?1000:30000);Stage(quick?"quick warmup":"idle 30 seconds");await CheckedDelay(quick?1000:270000);Stage(quick?"quick pre-cycles":"background 5 minutes");
            page=new SettingsWindow(store,ball.ResetPosition,()=>{});windows.Add(new(page));Ui.Present(page);await CheckedDelay(3000);Stage("settings visible");page.AppWindow.Hide();await CheckedDelay(3000);Stage("settings hidden");
            for(int i=0;i<100;i++){var time=System.Diagnostics.Stopwatch.StartNew();Ui.Present(page);await CheckedDelay(20);timings.Add(time.Elapsed.TotalMilliseconds);page.AppWindow.Hide();await CheckedDelay(20);}Stage("100 settings show/hide cycles");page.Close();page=null;
            for(int i=0;i<100;i++){page=new SettingsWindow(store,ball.ResetPosition,()=>{});windows.Add(new(page));Ui.Present(page);await CheckedDelay(30);page.Close();page=null;await CheckedDelay(70);if(i%10==9)Stage("settings create/close "+(i+1));using var p=System.Diagnostics.Process.GetCurrentProcess();if(p.PrivateMemorySize64>1500L*1048576)throw new InvalidOperationException("Resource study stopped above 1500 MiB private bytes");}
            Stage("100 settings create/close cycles complete");
            while(!quick&&watch.Elapsed.TotalSeconds<1800)await CheckedDelay(1000);
            Stage(quick?"quick cycles complete":"30 minutes complete");File.WriteAllText(Path.Combine(AppContext.BaseDirectory,resourcePrefix+"-result.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Quick=quick,Version=typeof(App).Assembly.GetName().Version?.ToString(),TitlebarBaseline=Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--resource-baseline"),Stages=stages,UiPresentReturnPlus20msDelay=timings,Limitations="Isolated config; real media/radio initialization; no global touch capture or external key input; UI timing is dispatcher scheduling proxy, not photon latency. External sampler records resources."},new System.Text.Json.JsonSerializerOptions{WriteIndented=true}));
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,resourcePrefix+"-result.json"),error.ToString());}finally{page?.Close();Shutdown();}
    }
    private async Task HintStyleCheckAsync()
    {
        Window? background=null;
        try{
            var area=Win32.Monitor(ball.Center).rcMonitor;
            background=new Window{Content=new Grid{Background=new Microsoft.UI.Xaml.Media.SolidColorBrush(Windows.UI.Color.FromArgb(255,36,74,108))}};
            Ui.ConfigureOverlay(background);background.AppWindow.MoveAndResize(new(area.Left,area.Top,area.Width,area.Height));Ui.Present(background);await Task.Delay(200);
            using var hint=new CenterHint();hint.Show(new(){Label="音量 +"},ball.Center,0);await Task.Delay(90);CaptureScreen("hint-style-mid");await Task.Delay(1500);CaptureScreen("hint-style");hint.Hide();
        }
        catch(Exception error){Environment.ExitCode=1;Log(error);}
        finally{background?.Close();Shutdown();}
    }
    private async Task PanelTopFadeCheckAsync()
    {
        try{
#if DEBUG
            PanelShadow.DebugCompactRasterOverride=Environment.GetCommandLineArgs().Contains("--active-memory-full-shadow")?false:null;
#endif
            center=MakeCenter();center.ShowPanel(ball.Center,true,true,EdgeKind.TopRight);await Task.Delay(160);
            double start=center.ContentOpacity,startShadow=center.ShadowOpacity;
            center.UpdateGesture(1200);await Task.Delay(80);
            double full=center.ContentOpacity,fullShadow=center.ShadowOpacity;
#if DEBUG
            center.CheckCompactShadowPlacement(true);
#endif
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"panel-top-fade-check.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Start=start,StartShadow=startShadow,AtFull=full,AtFullShadow=fullShadow},new System.Text.Json.JsonSerializerOptions{WriteIndented=true}));
        }catch(Exception error){Environment.ExitCode=1;Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"panel-top-fade-check.json"),error.ToString());}
        finally{Shutdown();}
    }
    private async Task PanelSideFadeCheckAsync()
    {
        try{
#if DEBUG
            PanelShadow.DebugCompactRasterOverride=Environment.GetCommandLineArgs().Contains("--active-memory-full-shadow")?false:null;
#endif
            center=MakeCenter();center.ShowPanel(ball.Center,true,false,EdgeKind.Right);await Task.Delay(160);
            double start=center.ContentOpacity,startShadow=center.ShadowOpacity;
            center.UpdateGesture(200);await Task.Delay(80);double mid=center.ContentOpacity;CaptureUi(center,"side-fade-mid");CaptureArea(center,"side-fade-area",40);CaptureScreen("side-fade-screen");
            center.UpdateGesture(1200);await Task.Delay(80);double full=center.ContentOpacity;
            center.HidePanel();await Task.Delay(120);double hiding=center.ContentOpacity;await Task.Delay(260);double hidden=center.ContentOpacity;
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"panel-side-fade-check.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Start=start,StartShadow=startShadow,At200DIP=mid,AtFull=full,Hiding=hiding,Hidden=hidden},new System.Text.Json.JsonSerializerOptions{WriteIndented=true}));
        }catch(Exception error){Environment.ExitCode=1;Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"panel-side-fade-check.json"),error.ToString());}
        finally{Shutdown();}
    }
    private async Task InputTimingCheckAsync()
    {
        try{var result=await KeyboardInput.MeasureDoubleTapAsync();File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"input-timing-check.txt"),"PASS: "+result);}
        catch(Exception error){File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"input-timing-check.txt"),error.ToString());}
        finally{Shutdown();}
    }
    private async Task V0828SmokeTest()
    {
        var samples=new System.Collections.Generic.List<object>();
        void Sample(string stage){using var p=System.Diagnostics.Process.GetCurrentProcess();p.Refresh();samples.Add(new{Stage=stage,PrivateBytes=p.PrivateMemorySize64,WorkingSetBytes=p.WorkingSet64,Handles=p.HandleCount,ManagedBytes=GC.GetTotalMemory(false)});}
        try{
            Sample("startup");
            store.Value.Gamepad.Enabled=true;using(var fixture=new VirtualGamepad(store,(_,_)=>{})){await fixture.CheckCenterClicksAsync();}store.Value.Gamepad.Enabled=false;
            for(int cycle=0;cycle<8;cycle++){
                var page=new SettingsWindow(store,ball.ResetPosition,()=>{});Ui.Present(page);await Task.Delay(400);await page.CheckV0828Async();page.Close();page=null;
                await Task.Delay(1500);Sample("settings closed "+cycle);
            }
            store.Value.BallEnabled=false;store.Value.TopEdgeEnabled=false;store.Value.EdgeSwitcherEnabled=false;store.Value.MultiTouch.Enabled=false;store.Value.Gamepad.Enabled=false;store.Value.VirtualTouchpad.Enabled=false;store.Value.MouseJoysticks.Pointer.Enabled=false;store.Value.MouseJoysticks.RightDrag.Enabled=false;foreach(var profile in store.Value.ArkProfiles)profile.Options!.ArkEnabled=false;store.Save();
            await Task.Delay(15000);Sample("features disabled, 15 seconds idle; no forced GC or working set trimming");
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0828-ui-test.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Scenario="Eight settings create/navigate/reset/close cycles; joystick center single/double/cancel/drag tests; gesture selector, Dial toggle, native document layout; isolated settings",Samples=samples},new System.Text.Json.JsonSerializerOptions{WriteIndented=true}));
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0828-ui-test.json"),error.ToString());}finally{Shutdown();}
    }
    private async Task V0827SmokeTest(){SettingsWindow? page=null;
        async Task Capture(Window window,string name){var render=new Microsoft.UI.Xaml.Media.Imaging.RenderTargetBitmap();await render.RenderAsync((UIElement)window.Content);var pixels=await render.GetPixelsAsync();using var reader=Windows.Storage.Streams.DataReader.FromBuffer(pixels);var bytes=new byte[(int)pixels.Length];reader.ReadBytes(bytes);using var stream=new Windows.Storage.Streams.InMemoryRandomAccessStream();var encoder=await Windows.Graphics.Imaging.BitmapEncoder.CreateAsync(Windows.Graphics.Imaging.BitmapEncoder.PngEncoderId,stream);encoder.SetPixelData(Windows.Graphics.Imaging.BitmapPixelFormat.Bgra8,Windows.Graphics.Imaging.BitmapAlphaMode.Premultiplied,(uint)render.PixelWidth,(uint)render.PixelHeight,96,96,bytes);await encoder.FlushAsync();stream.Seek(0);using var png=new Windows.Storage.Streams.DataReader(stream);await png.LoadAsync((uint)stream.Size);var image=new byte[(int)stream.Size];png.ReadBytes(image);File.WriteAllBytes(Path.Combine(AppContext.BaseDirectory,name+".png"),image);}
        try{var events=new System.Collections.Generic.List<Core.PadEvent>();using(var pad=new VirtualTouchpad(store,events.Add))pad.CheckSideButtons();if(events.FindAll(e=>e.Kind=="Down"&&e.Button==0x201).Count!=2||events.FindAll(e=>e.Kind=="Down"&&e.Button==0x202).Count!=2||events.FindAll(e=>e.Kind=="Up").Count!=4)throw new InvalidOperationException("侧边按键命中错误");
            foreach(bool right in new[]{false,true}){events.Clear();using var stick=new MouseJoystickWindow(store,right,events.Add);await stick.CheckAsync();if(!events.Exists(e=>e.Kind=="Move")||right&&(!events.Exists(e=>e.Kind=="Down")||!events.Exists(e=>e.Kind=="Up")))throw new InvalidOperationException("独立摇杆输入不完整");}
            page=new SettingsWindow(store,ball.ResetPosition,()=>{});Ui.Present(page);await page.CheckV0827Async(Capture);
            var process=System.Diagnostics.Process.GetCurrentProcess();page.ShowPageForCapture(0);await Task.Delay(1000);process.Refresh();var initial=new{PrivateBytes=process.PrivateMemorySize64,WorkingSet=process.WorkingSet64,Handles=process.HandleCount};
            var timings=new System.Collections.Generic.List<double>();for(int round=0;round<24;round++){var watch=System.Diagnostics.Stopwatch.StartNew();page.ShowPageForCapture(round%6);await Task.Delay(1);timings.Add(watch.Elapsed.TotalMilliseconds);}page.ShowPageForCapture(0);await Task.Delay(1500);process.Refresh();var after=new{PrivateBytes=process.PrivateMemorySize64,WorkingSet=process.WorkingSet64,Handles=process.HandleCount};var cpu=process.TotalProcessorTime;var idle=System.Diagnostics.Stopwatch.StartNew();await Task.Delay(10000);process.Refresh();double idleCpu=(process.TotalProcessorTime-cpu).TotalMilliseconds/idle.Elapsed.TotalMilliseconds/Environment.ProcessorCount*100;timings.Sort();File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0827-performance.json"),System.Text.Json.JsonSerializer.Serialize(new{Scenario="x64 isolated smoke; warm settings navigation, 24 switches; 10-second idle with settings open. Not physical touch latency or before/after comparison.",initial,after,IdleCpuPercent=idleCpu,NavigationP50Ms=timings[timings.Count/2],NavigationP95Ms=timings[(int)(timings.Count*.95)],Samples=timings.Count},new System.Text.Json.JsonSerializerOptions{WriteIndented=true}));
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0827-ui-test.txt"),"PASS: side-button down/up; independent joystick motion/right-hold/edit/hide release; shared application selectors; gesture profiles; separate mouse joystick tab; live wheel preview. Input recorded only, no real input sent. Screenshots and resource sample saved.");
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0827-ui-test.txt"),error.ToString());}finally{page?.Close();Shutdown();}}
    private async Task V0825SmokeTest(){try{using(var pad=new VirtualTouchpad(store))await pad.CheckTopButtonsAsync();var page=new SettingsWindow(store,ball.ResetPosition,()=>{});try{Ui.Present(page);page.CheckV0825Bindings();}finally{page.Close();}File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0825-ui-test.txt"),"PASS: top left/right buttons reach app-owned test window; opacity redraw. No clicks sent to other applications.");}catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0825-ui-test.txt"),error.ToString());}finally{Shutdown();}}
    private async Task V0824SmokeTest(){try{var events=new System.Collections.Generic.List<Core.PadEvent>();using(var pad=new VirtualTouchpad(store,events.Add))pad.CheckNative();if(!events.Exists(e=>e.Kind=="Down"&&e.Button==0x201)||!events.Exists(e=>e.Kind=="Up"&&e.Button==0x201))throw new InvalidOperationException("顶部按键未释放");File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0824-ui-test.txt"),"PASS: top/bottom button zones and release; joystick settings synchronization and bounds; no synthetic cursor overlay. No real input injected.");}catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0824-ui-test.txt"),error.ToString());}finally{Shutdown();}}
    private async Task V0823SmokeTest(){try{var events=new System.Collections.Generic.List<Core.PadEvent>();using(var surface=new VirtualTouchpad(store,events.Add)){surface.CheckNative();surface.CheckV0823();}if(!events.Exists(e=>e.Kind=="Up"))throw new InvalidOperationException("触摸板未释放按键");await KeyboardInput.CheckRepeatAsync();File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0823-ui-test.txt"),"PASS: TY touchpad resize, shake-to-close, button release; held-key/wheel repeat and shared release. No real input injected. Physical cursor suppression requires target touchscreen testing.");}catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0823-ui-test.txt"),error.ToString());}finally{Shutdown();}}
    private async Task V0822SmokeTest(){SettingsWindow? page=null;try{await KeyboardInput.CheckRepeatAsync();store.Value.Gamepad.Enabled=true;store.Save();using(var pad=new VirtualGamepad(store,(_,_)=>{}))pad.CheckV0822();var events=new System.Collections.Generic.List<Core.PadEvent>();using(var surface=new VirtualTouchpad(store,events.Add))surface.CheckNative();if(!events.Exists(e=>e.Kind=="Down"&&e.Button==0x201)||!events.Exists(e=>e.Kind=="Up"&&e.Button==0x201))throw new InvalidOperationException("触摸板隐藏时没有释放底部左键");using(var hint=new RectangleHintWindow())await hint.CheckV0822();page=new SettingsWindow(store,ball.ResetPosition,()=>{});Ui.Present(page);page.Activate();page.CheckV0822Settings();File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0822-ui-test.txt"),"PASS: held-key and wheel repeat; shared mouse release; joystick/button resize and two-finger drag; touchpad handle and button cancellation; region-bounded fixed hint host and transition pixels and explicit icons; shared appearance editor after functions; separate keyboard/touchpad tabs. No real input injected.");}catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0822-ui-test.txt"),error.ToString());}finally{page?.Close();Shutdown();}}
    private async Task V0821SmokeTest()
    {
        SettingsWindow? page=null;
        try{
            foreach(int key in new[]{87,0x11,0x27,0x13,0xAD}){var packet=InputPackets.Build(key,false);if(packet.type!=1||key==87&&(packet.data.ki.wScan!=0x11||packet.data.ki.wVk!=0)||key==0x13&&packet.data.ki.wVk!=0x13)throw new InvalidOperationException("键盘输入包错误");}
            foreach(int key in new[]{0x201,0x202,0x203}){var down=InputPackets.Build(key,false);var up=InputPackets.Release(down);if(down.type!=0||up.data.mi.dwFlags!=down.data.mi.dwFlags*2)throw new InvalidOperationException("鼠标释放格式错误");}
            if(InputPackets.Build(0x204,false).data.mi.mouseData!=120||unchecked((int)InputPackets.Build(0x205,false).data.mi.mouseData)!=-120)throw new InvalidOperationException("滚轮方向错误");
            if(ActionNames.Icon(new(){Kind=ActionKind.Keys}).Length!=0||ActionNames.Icon(new(){Kind=ActionKind.Launch}).Length!=0||ActionNames.Icon(GestureAction.BuiltIn("StartMenu")).Length!=0||ActionNames.Icon(GestureAction.BuiltIn("Gamepad"))!="\uECE9")throw new InvalidOperationException("默认图标范围错误");
            store.Value.Gamepad.Enabled=true;store.Value.Gamepad.ShowLayoutSelector=true;store.Save();using(var pad=new VirtualGamepad(store,(_,_)=>{}))pad.CheckV0821();
            using(var hint=new RectangleHintWindow())await hint.CheckWidthAnimation();
            ark!.CheckAllPinned();
            page=new SettingsWindow(store,ball.ResetPosition,()=>{});Ui.Present(page);page.Activate();await page.CheckV0821Settings();
            DesktopVisibility.SetLocked(true);try{if(DesktopVisibility.CanShow(Ui.Handle(page)))throw new InvalidOperationException("锁屏未隐藏设置");controlGestureOwned=false;HandleControlGesture(new(EdgeKind.Bottom,EdgePhase.Begin,ball.Center,0,0));if(controlGestureOwned)throw new InvalidOperationException("锁屏响应了底边手势");}finally{DesktopVisibility.SetLocked(false);}
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0821-ui-test.txt"),"PASS: automatic scan codes with Pause fallback; mouse button release and wheel directions; hint icon allow-list and bounded eased HWND; layout selector resize; edit selection and independent copy; added control revealed; wide/narrow editors; add bubble; Ark pin-all preserves independent pins; lock dispatch guard. No keyboard/mouse input injected. Physical lock screen and games NOT tested.");
        }catch(Exception e){Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0821-ui-test.txt"),e.ToString());}finally{page?.Close();Shutdown();}
    }
    private async Task V0820SmokeTest()
    {
        SettingsWindow? page=null;
        async Task Capture(Window window,string name){var render=new Microsoft.UI.Xaml.Media.Imaging.RenderTargetBitmap();await render.RenderAsync((UIElement)window.Content);var pixels=await render.GetPixelsAsync();using var reader=Windows.Storage.Streams.DataReader.FromBuffer(pixels);var bytes=new byte[(int)pixels.Length];reader.ReadBytes(bytes);using var stream=new Windows.Storage.Streams.InMemoryRandomAccessStream();var encoder=await Windows.Graphics.Imaging.BitmapEncoder.CreateAsync(Windows.Graphics.Imaging.BitmapEncoder.PngEncoderId,stream);encoder.SetPixelData(Windows.Graphics.Imaging.BitmapPixelFormat.Bgra8,Windows.Graphics.Imaging.BitmapAlphaMode.Premultiplied,(uint)render.PixelWidth,(uint)render.PixelHeight,96,96,bytes);await encoder.FlushAsync();stream.Seek(0);using var png=new Windows.Storage.Streams.DataReader(stream);await png.LoadAsync((uint)stream.Size);var image=new byte[(int)stream.Size];png.ReadBytes(image);File.WriteAllBytes(Path.Combine(AppContext.BaseDirectory,name+".png"),image);}

        try{
            var layout=store.Value.Gamepad.Layouts[0];layout.Shields!.Clear();layout.Shields.Add(new(){Enabled=true,Width=300,Height=200});layout.Shields.Add(new(){Enabled=true,Width=250,Height=180});store.Value.Gamepad.Enabled=true;store.Save();
            using(var pad=new VirtualGamepad(store,(_,_)=>{})){if(pad.ShieldCount!=2)throw new InvalidOperationException("多个区域未创建");pad.SetSuppressed(true);pad.SetSuppressed(false);}
            var down=GamepadKeyboard.Build(87,0x11,true,false).data.ki;var up=GamepadKeyboard.Build(87,0x11,true,true).data.ki;var right=GamepadKeyboard.Build(0x27,0xe04d,true,false).data.ki;var standard=GamepadKeyboard.Build(87,0x11,false,false).data.ki;
            if(down.wVk!=0||down.wScan!=0x11||down.dwFlags!=8||up.dwFlags!=10||right.wScan!=0x4d||right.dwFlags!=9||standard.wVk!=87||standard.wScan!=0||standard.dwFlags!=0)throw new InvalidOperationException("扫描码格式错误");
            using(var hint=new RectangleHintWindow()){await hint.CheckWidthAnimation();await Capture(hint,"hint-easing-v0820");}
            EnsureDial().CheckSelectionHint();
            page=new SettingsWindow(store,ball.ResetPosition,()=>{});Ui.Present(page);page.Activate();page.CheckV0820Settings();await Task.Delay(250);await Capture(page,"gamepad-layout-v0820");page.ShowPageForCapture(1,1);await Task.Delay(100);page.ScrollWheelBinding();await Task.Delay(250);await Capture(page,"wheel-directions-v0820");
            var overviewCheck=new StageSwitcherWindow(true,store);try{overviewCheck.CheckDarkOverview();}finally{overviewCheck.Close();}
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0820-ui-test.txt"),"PASS: width easing with fixed native surface, Dial selection hint, eight sectors, layout button order, grouped add buttons, two shields, scan-code/extended-key packet construction, dark overview. Actual Dragon Age Origins input NOT TESTED.");
        }catch(Exception e){Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0820-ui-test.txt"),e.ToString());}finally{page?.Close();Shutdown();}
    }
    private async Task V0819SmokeTest()
    {
        SettingsWindow? page=null;
        async Task Capture(Window window,string name){var render=new Microsoft.UI.Xaml.Media.Imaging.RenderTargetBitmap();await render.RenderAsync((UIElement)window.Content);var pixels=await render.GetPixelsAsync();using var reader=Windows.Storage.Streams.DataReader.FromBuffer(pixels);var bytes=new byte[(int)pixels.Length];reader.ReadBytes(bytes);using var stream=new Windows.Storage.Streams.InMemoryRandomAccessStream();var encoder=await Windows.Graphics.Imaging.BitmapEncoder.CreateAsync(Windows.Graphics.Imaging.BitmapEncoder.PngEncoderId,stream);encoder.SetPixelData(Windows.Graphics.Imaging.BitmapPixelFormat.Bgra8,Windows.Graphics.Imaging.BitmapAlphaMode.Premultiplied,(uint)render.PixelWidth,(uint)render.PixelHeight,96,96,bytes);await encoder.FlushAsync();stream.Seek(0);using var png=new Windows.Storage.Streams.DataReader(stream);await png.LoadAsync((uint)stream.Size);var image=new byte[(int)stream.Size];png.ReadBytes(image);File.WriteAllBytes(Path.Combine(AppContext.BaseDirectory,name+".png"),image);}

        try{
            store.Value.Gamepad.Enabled=true;store.Value.Gamepad.EnsureLayouts();store.Value.Gamepad.Layouts[0].Shields![0].Enabled=true;store.Value.Gamepad.Controls.Add(new(){Joystick=true,Name="右摇杆",Size=140});
            foreach(var style in new[]{"Square","Rounded"})store.Value.Gamepad.Controls.Add(new(){Name=style,Style=style,Width=150,Height=70,CornerRadius=22,Text="跳跃",Icon="\uECE9"});store.Save();
            var calls=new System.Collections.Generic.List<string>();using(var pad=new VirtualGamepad(store,(keys,down)=>calls.Add((down?"D":"U")+string.Join(",",keys)))){pad.CheckStyles(AppContext.BaseDirectory);if(calls.Count<2||!calls[^1].StartsWith("U"))throw new InvalidOperationException("摇杆输入未释放");}
            page=new SettingsWindow(store,ball.ResetPosition,()=>{});Ui.Present(page);page.Activate();page.CheckV0819Settings();await Task.Delay(300);await Capture(page,"gamepad-settings-v0819");page.ScrollGamepadDirection();await Task.Delay(300);await Capture(page,"gamepad-directions-v0819");
            center??=MakeCenter();for(int i=0;i<3;i++){center.ShowPanel(ball.Center);SyncArkVisibility();if(gamepad?.IsSuppressed!=true)throw new InvalidOperationException("控制中心没有隐藏摇杆");center.HidePanel();await Task.Delay(300);}
            if(store.Value.ControlCenterOpenCount!=3||!store.Value.LauncherHintDismissed)throw new InvalidOperationException("三次后说明清理失败");
            DesktopVisibility.DebugSetLocked(true);if(DesktopVisibility.CanShow(Ui.Handle(page))||DesktopVisibility.CanShow(Ui.Handle(center))||gamepad?.IsSuppressed!=true)throw new InvalidOperationException("锁屏显示规则不符");DesktopVisibility.DebugSetLocked(false);
            if(!await DesktopVisibility.DebugTestLateWindowRestoreAsync())throw new InvalidOperationException("Late-window restoration or intentional suppression failed.");
            bool savedBall=store.Value.BallEnabled;
            try{
                store.Value.BallEnabled=true;ball.SetVisible(true);
                DesktopVisibility.DebugSetLocked(true);
                if(ball.DebugDesktopVisible)throw new InvalidOperationException("Touch dot visible during lock.");
                DesktopVisibility.DebugSetLocked(false);await Task.Delay(300);
                if(!TabletRuntime.Paused&&!ball.DebugDesktopVisible)throw new InvalidOperationException("Touch dot not restored after unlock.");
                DesktopVisibility.DebugSetLocked(true);store.Value.BallEnabled=false;
                DesktopVisibility.DebugSetLocked(false);await Task.Delay(300);
                if(ball.DebugDesktopVisible)throw new InvalidOperationException("Disabled touch dot restored after unlock.");
            }finally{store.Value.BallEnabled=savedBall;ball.SetVisible(savedBall);}
            using(var hint=new RectangleHintWindow()){hint.Show(new(){Kind=ActionKind.BuiltIn,Command="Gamepad"},ball.Center,0);await Task.Delay(300);hint.CheckAdaptiveWidth();}
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0819-ui-test.json"),"PASS: styles, shield bounds and no-activation, direction arc, navigation, lazy editors, input release, panel suppression, simulated lock policy, late-window restore, intentional suppression and touch-dot recovery, third-open cleanup, adaptive hint and icon. Physical ARM64 touch and lock screen NOT TESTED.");
        }catch(Exception e){Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0819-ui-test.json"),e.ToString());}finally{DesktopVisibility.DebugSetLocked(false);page?.Close();Shutdown();}
    }
    private async Task V0818SmokeTest()
    {
        SettingsWindow? page=null;
        async Task Capture(Window window,string name){var render=new Microsoft.UI.Xaml.Media.Imaging.RenderTargetBitmap();await render.RenderAsync((UIElement)window.Content);var pixels=await render.GetPixelsAsync();using var reader=Windows.Storage.Streams.DataReader.FromBuffer(pixels);var bytes=new byte[(int)pixels.Length];reader.ReadBytes(bytes);using var stream=new Windows.Storage.Streams.InMemoryRandomAccessStream();var encoder=await Windows.Graphics.Imaging.BitmapEncoder.CreateAsync(Windows.Graphics.Imaging.BitmapEncoder.PngEncoderId,stream);encoder.SetPixelData(Windows.Graphics.Imaging.BitmapPixelFormat.Bgra8,Windows.Graphics.Imaging.BitmapAlphaMode.Premultiplied,(uint)render.PixelWidth,(uint)render.PixelHeight,96,96,bytes);await encoder.FlushAsync();stream.Seek(0);using var png=new Windows.Storage.Streams.DataReader(stream);await png.LoadAsync((uint)stream.Size);var image=new byte[(int)stream.Size];png.ReadBytes(image);File.WriteAllBytes(Path.Combine(AppContext.BaseDirectory,name+".png"),image);}
        try{
            await ball.CheckMaskAsync();ball.SetVisible(false);ark?.SetSuppressed(true);
            store.Value.MultiTouch.EdgeEnabled=true;store.Value.EdgeGestures[2]=GestureAction.BuiltIn("Overview");var screen=Win32.Monitor(ball.Center).rcMonitor;var origin=new Win32.POINT((screen.Left+screen.Right)/2,screen.Bottom);
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Begin,origin,0,0));HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Update,origin,450,0));if(!bottomStartOpened||bottomCards)throw new InvalidOperationException("450 DIP 未触发开始菜单。");HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.End,origin,450,0));
            page=new SettingsWindow(store,ball.ResetPosition,()=>{});Ui.Present(page);page.Activate();await Task.Delay(700);page.CheckV0818Settings();await Task.Delay(250);await Capture(page,"settings-v0818");
            string fixture=Path.Combine(AppContext.BaseDirectory,"Assets","TouchToys.png");await TouchFilePicker.CheckAsync(page,fixture,Capture);
            var padStore=new SettingsStore(Path.Combine(AppContext.BaseDirectory,"smoke-state","pad"));padStore.Value.Gamepad.Enabled=true;var padEvents=new System.Collections.Generic.List<string>();using(var pad=new VirtualGamepad(padStore,(keys,down)=>padEvents.Add((down?"down:":"up:")+string.Join(",",keys)))){pad.CheckControls(AppContext.BaseDirectory);padStore.Save();if(padEvents.Count<2||!padEvents[^1].StartsWith("up:"))throw new InvalidOperationException("屏幕按钮没有成对释放。");}
            using(var hint=new RectangleHintWindow()){hint.Show(new(){Label="音量 25%",TextColor="#FFFFFF"},ball.Center,0);await Task.Delay(350);await hint.CheckThemeAsync();await Capture(hint,"hint-v0818");}
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0818-ui-test.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",TouchFileSelectionAndCancel=true,MaskLifecycle=true,Fixed450DIP=true,HintThemes=true,KeyboardOnlySettings=true,GamepadLayoutAndRelease=true,PhysicalTouchAndSound="NOT_TESTED",Timestamp=DateTimeOffset.Now}));
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0818-ui-test.json"),error.ToString());Environment.ExitCode=1;}finally{page?.Close();Shutdown();}
    }
    private async Task V0817SmokeTest()
    {
        SettingsWindow? page=null;
        try{
            object Memory(){using var p=System.Diagnostics.Process.GetCurrentProcess();p.Refresh();return new{WorkingSetMiB=Math.Round(p.WorkingSet64/1048576d,1),PrivateMiB=Math.Round(p.PrivateMemorySize64/1048576d,1),ManagedMiB=Math.Round(GC.GetTotalMemory(false)/1048576d,1)};}
            ball.SetVisible(false);ark?.SetSuppressed(true);await Task.Delay(1500);var idle=Memory();
            store.Value.MultiTouch.EdgeEnabled=true;store.Value.EdgeGestures[2]=GestureAction.BuiltIn("Overview");
            await edgeGesture!.CheckBottomIndicatorAsync();
            if(edgeGesture.IsRefreshActive)throw new InvalidOperationException("隐藏后仍读取屏幕。");
            edgeGesture.ShowBottomIndicator();edgeGesture.SuppressIndicator(true);if(edgeGesture.IsRefreshActive)throw new InvalidOperationException("抑制指示器后仍读取屏幕。");
            var screen=Win32.Monitor(ball.Center).rcMonitor;var origin=new Win32.POINT((screen.Left+screen.Right)/2,screen.Bottom-1);
            double distance=screen.Height/3d/Win32.Scale(origin)+1;
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Begin,origin,0,0));HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Update,origin,distance,0));
            if(!bottomStartOpened||bottomCards)throw new InvalidOperationException("上滑跨越三分之一未立即打开开始菜单。");
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Update,origin,distance+20,0));if(bottomCards)throw new InvalidOperationException("同次滑动重复打开任务卡片。");
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.End,origin,distance+20,0));if(bottomStartOpened)throw new InvalidOperationException("滑动锁没有释放。");
            var unsafeTarget=new SystemInputControl.Candidate(1,0,0,0,"TextInputHost.exe","Windows.UI.Core.CoreWindow",true,new(0,0,1440,960),0,0,192,null,"");
            bool rejected=false;try{await TouchpadControl.SelectAsync(unsafeTarget);}catch(InvalidOperationException error){rejected=error.Message.Contains("共享");}
            if(!rejected||NativeTouchpad.IsSurface(unsafeTarget))throw new InvalidOperationException("共享宿主仍可选作触摸板。");
            page=new SettingsWindow(store,ball.ResetPosition,()=>{});Ui.Present(page);page.Activate();await Task.Delay(1800);await page.CheckIndicatorSettingsAsync();await Task.Delay(1000);
            var shot=await WindowSnapshot.Capture(Ui.Handle(page),default);if(shot!=null)File.WriteAllBytes(Path.Combine(AppContext.BaseDirectory,"gesture-v0817.png"),shot);
            var render=new Microsoft.UI.Xaml.Media.Imaging.RenderTargetBitmap();await render.RenderAsync((UIElement)page.Content);
            var pixels=await render.GetPixelsAsync();using(var reader=Windows.Storage.Streams.DataReader.FromBuffer(pixels)){
                var bytes=new byte[(int)pixels.Length];reader.ReadBytes(bytes);using var stream=new Windows.Storage.Streams.InMemoryRandomAccessStream();
                var encoder=await Windows.Graphics.Imaging.BitmapEncoder.CreateAsync(Windows.Graphics.Imaging.BitmapEncoder.PngEncoderId,stream);
                encoder.SetPixelData(Windows.Graphics.Imaging.BitmapPixelFormat.Bgra8,Windows.Graphics.Imaging.BitmapAlphaMode.Premultiplied,(uint)render.PixelWidth,(uint)render.PixelHeight,96,96,bytes);await encoder.FlushAsync();stream.Seek(0);
                using var png=new Windows.Storage.Streams.DataReader(stream);await png.LoadAsync((uint)stream.Size);var image=new byte[(int)stream.Size];png.ReadBytes(image);File.WriteAllBytes(Path.Combine(AppContext.BaseDirectory,"gesture-content-v0817.png"),image);
            }
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0817-ui-test.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Idle=idle,AfterTaskCardsAndSettings=Memory(),HiddenIndicatorPollingStopped=true,ImmediateStartMenuOnce=true,UnsafeSharedHostRejected=true,NativeInputHardware="NOT_TESTED",Timestamp=DateTimeOffset.Now}));
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0817-ui-test.json"),error.ToString());Environment.ExitCode=1;}finally{page?.Close();Shutdown();}
    }
    private async Task V0816SmokeTest()
    {
        SettingsWindow? page=null;
        try{
            object Memory(){using var p=System.Diagnostics.Process.GetCurrentProcess();p.Refresh();return new{WorkingSetMiB=Math.Round(p.WorkingSet64/1048576d,1),PrivateMiB=Math.Round(p.PrivateMemorySize64/1048576d,1),ManagedMiB=Math.Round(GC.GetTotalMemory(false)/1048576d,1)};}
            ball.SetVisible(false);ark?.SetSuppressed(true);await Task.Delay(1500);var idle=Memory();
            if(InputControl.RecoveryPath==TouchpadControl.RecoveryPath||InputControl.Layout==TouchpadControl.Layout)throw new InvalidOperationException("输入面板状态没有隔离。");
            using(var keyboard=new SystemInputPage(InputControl,store))using(var pad=new SystemInputPage(TouchpadControl,store)){keyboard.CheckPercentSteps();pad.CheckPercentSteps();}
            page=new SettingsWindow(store,ball.ResetPosition,()=>{});page.Activate();await Task.Delay(250);var basic=Memory();
            page.ShowPageForCapture(5);await Task.Delay(250);var shot=await WindowSnapshot.Capture(Ui.Handle(page),default);if(shot!=null)File.WriteAllBytes(Path.Combine(AppContext.BaseDirectory,"input-v0816.png"),shot);var input=Memory();page.Close();page=null;
            await WindowPreview.Prewarm(true);await Task.Delay(3300);if(WindowSnapshot.HasDevice)throw new InvalidOperationException("闲置取图设备没有释放。");
            var afterPreview=Memory();
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0816-ui-test.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Idle=idle,BasicSettings=basic,InputSettings=input,AfterPreviewIdle=afterPreview,IndependentInputJournals=true,IdleCaptureDeviceReleased=true,NativeInputHardware="NOT_TESTED",Timestamp=DateTimeOffset.Now}));
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0816-ui-test.json"),error.ToString());Environment.ExitCode=1;}finally{page?.Close();Shutdown();}
    }
    private async Task V0815SmokeTest()
    {
        try{
            ball.SetVisible(false);ark?.SetSuppressed(true);
            // Only the changed preview preparation and display paths are exercised.
            int previews=0;
            foreach(bool full in new[]{true,false}){
                var stage=new StageSwitcherWindow(full,store){IgnoreExternalDismissal=true};
                try{
                    ((FrameworkElement)stage.Content).IsHitTestVisible=false;stage.Show(ball.Center,true,full?EdgeKind.Bottom:EdgeKind.Left);
                    if(full)stage.UpdateBottomGesture(.4);else stage.UpdateGesture(180);await WindowPreview.PendingWarm;await Task.Delay(50);
                    if(stage.LivePreviewCount==0)throw new InvalidOperationException("手势展开过程中未准备任何缓存预览。");
                    stage.CheckPreviewGeometry();stage.CheckNoCardInstructions();previews+=stage.LivePreviewCount;
                    stage.EndGesture(1,false);await Task.Delay(350);if(!stage.IsOpen)throw new InvalidOperationException($"预览验证界面没有展开：full={full}, progress={stage.RevealProgress}。");CaptureUi(stage,full?"overview-v0815":"stage-v0815");stage.Hide();await Task.Delay(350);
                }finally{stage.Close();}
            }
            WindowPreview.ClearCache();int canceledSources=0,latePrepared=0;
            var canceledStage=new StageSwitcherWindow(false,store){IgnoreExternalDismissal=true};
            void ObserveLate(nint handle)=>latePrepared++;
            try{
                canceledStage.Show(ball.Center,true,EdgeKind.Left);
                canceledSources=WindowPreview.PendingWarmSourceCount;
                canceledStage.EndGesture(0,true);
                WindowPreview.Prepared+=ObserveLate;
                await WindowPreview.PendingWarm.WaitAsync(TimeSpan.FromSeconds(4));
                await Task.Delay(350);
                if(canceledSources==0||WindowPreview.PendingWarmSourceCount!=0||latePrepared!=0||canceledStage.IsOpen)
                    throw new InvalidOperationException($"Canceled preview warmup mismatch: selected={canceledSources}, pending={WindowPreview.PendingWarmSourceCount}, late={latePrepared}, open={canceledStage.IsOpen}");
            }finally{WindowPreview.Prepared-=ObserveLate;canceledStage.Close();}
            ShowSettings();await Task.Delay(300);
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0815-ui-test.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",PreviewsReadyDuringGesture=previews,CanceledSources=canceledSources,LatePrepared=latePrepared,Cancellation="PASS",TouchpadHardware="NOT_TESTED",ARM64Touch="NOT_TESTED",Timestamp=DateTimeOffset.Now}));
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0815-ui-test.json"),error.ToString());Environment.ExitCode=1;}finally{Shutdown();}
    }
    private async Task V0814SmokeTest()
    {
        try{
            ball.SetVisible(false);ark?.SetSuppressed(true);
            var scan=new QrScannerWindow();try{await scan.CheckLifecycleAsync();CaptureUi(scan,"scanner-v0814");}finally{scan.Close();}
            string retained=await DwmPreviewProbe.CheckAsync();
            int previews=0;
            foreach(bool full in new[]{true,false}){
                var stage=new StageSwitcherWindow(full,store){IgnoreExternalDismissal=true};
                try{stage.Show(ball.Center,false,full?EdgeKind.Bottom:EdgeKind.Left);await Task.Delay(450);await stage.WaitForPreviews();stage.CheckNoCardInstructions();stage.CheckPreviewGeometry();previews+=stage.LivePreviewCount;CaptureUi(stage,full?"overview-v0814":"stage-v0814");await stage.CheckPreviewScrollAsync();stage.Hide();await Task.Delay(350);}
                finally{stage.Close();}
            }
            using(var page=new SystemInputPage(InputControl,store)){
                page.CheckPercentSteps();var window=new Window{Content=page,Title="透明度设置验证"};Ui.ConfigureOverlay(window);window.AppWindow.Resize(new(650,700));Ui.Present(window);await Task.Delay(180);CaptureUi(window,"opacity-v0814");window.Close();
            }
            await ark!.CheckPinnedDoubleClickAsync();
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0814-ui-test.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Retained=retained,Previews=previews,CameraLifecycleCycles=20,CameraHardware="NOT_TESTED",NativeKeyboardHardware="NOT_TESTED",ARM64Touch="NOT_TESTED",Timestamp=DateTimeOffset.Now}));
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0814-ui-test.json"),error.ToString());Environment.ExitCode=1;}finally{Shutdown();}
    }
    private async Task V0813SmokeTest()
    {
        try{
            ball.SetVisible(false);await ark!.CheckPinnedDoubleClickAsync();
            if(v0813KeyEvents.Count!=6||v0813KeyEvents[0]!=v0813KeyEvents[2]||v0813KeyEvents[1]!=v0813KeyEvents[3]||!v0813KeyEvents[0].StartsWith("down:")||!v0813KeyEvents[5].StartsWith("up:"))throw new InvalidOperationException("持续按住事件不配对。");
            bool cleaned=false;using(var failed=new HeldKeys((_,down)=>{if(down)throw new InvalidOperationException("test partial send failure");cleaned=true;})){
                try{failed.Press(new[]{0x11,0x43});}catch(InvalidOperationException){}
                if(!cleaned||failed.Active)throw new InvalidOperationException("按下失败后没有清理按键。");
            }
            string retained=await DwmPreviewProbe.CheckAsync();
            center??=MakeCenter();center.ShowPanel(ball.Center);await Task.Delay(450);CaptureUi(center,"center-v0813");center.HidePanel();await Task.Delay(350);
            int cached=0;
            foreach(bool full in new[]{true,false}){
                var stage=new StageSwitcherWindow(full,store){IgnoreExternalDismissal=true};
                try{stage.Show(ball.Center,false,full?EdgeKind.Bottom:EdgeKind.Left);await Task.Delay(450);await stage.WaitForPreviews();stage.CheckPreviewOpacity();stage.CheckPreviewGeometry();if(stage.LivePreviewCount==0)throw new InvalidOperationException("任务界面没有预览图像。");cached+=stage.LivePreviewCount;CaptureUi(stage,full?"overview-v0813":"stage-v0813");await stage.CheckPreviewScrollAsync();stage.Hide();await Task.Delay(450);if(stage.LivePreviewCount!=0)throw new InvalidOperationException("隐藏后预览未释放。");}
                finally{stage.Close();}
            }
            InputControl.ResetControl();if(InputControl.Target!=null||InputControl.OpacityPassed)throw new InvalidOperationException("恢复后仍保留旧的原生输入目标。");
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0813-ui-test.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Retained=retained,CachedPreviews=cached,HeldKeyEvents=v0813KeyEvents,NativeKeyboardVisualAndTouch="NOT_TESTED",ARM64Touch="NOT_TESTED",Timestamp=DateTimeOffset.Now}));
        }catch(Exception e){Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0813-ui-test.json"),e.ToString());Environment.ExitCode=1;}finally{Shutdown();}
    }
    private async Task V0812SmokeTest()
    {
        try{
            ball.SetVisible(false);ark?.SetSuppressed(true);
            ShowSettings();await Task.Delay(600);settings!.ShowPageForCapture(5);
            InputControl.Baseline();var inputCandidates=InputControl.Scan();await InputControl.DiagnoseAsync();
            await Task.Delay(200);CaptureUi(settings,"native-input-v0812");settings.AppWindow.Hide();
            using(var hint=new RectangleHintWindow()){
                var action=new GestureAction{Label="音量 +",Icon="\uE767"};hint.Show(action,ball.Center,0);await Task.Delay(350);
                hint.Show(action,ball.Center,0);await Task.Delay(110);var state=hint.AnimationState;
                if(state.PreviousY>=0||state.CurrentY<=0||state.CurrentOpacity<=0||state.CurrentOpacity>=1)throw new InvalidOperationException("重复工具提示没有滚动。");
                CaptureUi(hint,"hint-roll-v0812");hint.Show(action,ball.Center,0);await Task.Delay(240);
                if(hint.AnimationState.CurrentY<=0)throw new InvalidOperationException("快速触发没有排入下一次滚动。");
                await Task.Delay(350);CaptureUi(hint,"hint-v0812");File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0812-hint-backdrop.txt"),((PanelBackdrop)hint.SystemBackdrop).Diagnostics);
            }
            center??=MakeCenter();center.ShowPanel(ball.Center);await Task.Delay(400);await center.CheckV0812Async(()=>CaptureUi(center,"center-v0812"));File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0812-center-frame.txt"),SystemPanelFrame.Diagnostics(Ui.Handle(center))+"\n"+center.BackdropDiagnostics);center.HidePanel();await Task.Delay(350);
            overview??=new StageSwitcherWindow(true,store){IgnoreExternalDismissal=true};overview.Show(ball.Center,true,EdgeKind.Bottom);await Task.Delay(200);
            overview.UpdateBottomGesture(.45);await Task.Delay(250);overview.CheckPreviewOpacity();overview.CheckPreviewGeometry();CaptureUi(overview,"overview-progress-v0812");int previews=overview.LivePreviewCount;
            overview.UpdateBottomGesture(1);await Task.Delay(250);overview.CheckPreviewOpacity();overview.CheckPreviewGeometry();await overview.CheckPreviewScrollAsync();CaptureUi(overview,"overview-v0812");File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0812-preview-geometry.json"),overview.PreviewGeometry());overview.Hide();await Task.Delay(450);
            if(overview.LivePreviewCount!=0)throw new InvalidOperationException("DWM 预览未释放。");
            File.Copy(InputControl.WriteReport(),Path.Combine(AppContext.BaseDirectory,"v0812-native-input.json"),true);
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0812-ui-test.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",InputCandidates=inputCandidates.Count,VisiblePreviews=previews,NativeKeyboardVisualAndTouch="NOT_TESTED",ARM64Touch="NOT_TESTED",Timestamp=DateTimeOffset.Now}));
        }catch(Exception e){Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0812-ui-test.json"),e.ToString());Environment.ExitCode=1;}finally{Shutdown();}
    }
    private async Task V0811SmokeTest()
    {
        try{
            ball.SetVisible(false);ark?.SetSuppressed(true);
            ShowSettings();await Task.Delay(600);settings!.ShowPageForCapture(5);await Task.Delay(250);CaptureUi(settings,"native-input-v0811");
            if(!settings.ExtendsContentIntoTitleBar)throw new InvalidOperationException("设置标题栏未统一。");
            await InputControl.DiagnoseAsync();string report=InputControl.WriteReport();
            // Exercise reversible Win32 APIs only against an isolated owned window.
            var cls=new Win32.WNDCLASS{lpfnWndProc=Win32.DefWindowProc,hInstance=Win32.GetModuleHandle(null),lpszClassName="TouchAssistant.InputFixture"};Win32.RegisterClass(ref cls);
            var fixture=Win32.CreateWindowEx(0,cls.lpszClassName,"",0x80000000,100,100,160,80,0,0,cls.hInstance,0);
            try{SystemInputControl.CheckOwnedWindow(fixture);}finally{Win32.DestroyWindow(fixture);}
            settings.DarkCapture(true);await Task.Delay(150);CaptureUi(settings,"settings-dark-v0811");settings.DarkCapture(false);settings.AppWindow.Hide();
            using(var hint=new RectangleHintWindow()){hint.Show(new(){Label="音量 +",Icon="\uE767"},ball.Center,0);await Task.Delay(300);hint.Show(new(){Label="音量 −",Icon="\uE767"},ball.Center,0);await Task.Delay(100);CaptureUi(hint,"hint-roll-v0811");hint.Hide();hint.Show(new(){Label="已撤销"},ball.Center,0);await Task.Delay(250);CaptureUi(hint,"hint-v0811");}
            center??=MakeCenter();center.ShowPanel(ball.Center);await Task.Delay(400);CaptureUi(center,"center-global-gestures-v0811");center.HidePanel();
            string zip=Path.Combine(AppContext.BaseDirectory,"v0811-diagnostics.zip");Diagnostics.Export(zip,store.Value,DiagnosticStatus,"isolated validation");using(var archive=System.IO.Compression.ZipFile.OpenRead(zip)){if(archive.GetEntry("native-input.json")==null)throw new InvalidOperationException("诊断包缺少原生输入报告。");}
            File.Copy(report,Path.Combine(AppContext.BaseDirectory,"v0811-native-input.json"),true);
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0811-ui-test.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",GlobalTouchCompatibility="Recognize-only; hardware input not tested",NativeWindowRollback="PASS (owned fixture)",NativeKeyboardVisualAndTouch="NOT_TESTED",ARM64TouchAndGames="NOT_TESTED",Timestamp=DateTimeOffset.Now}));
        }catch(Exception e){Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0811-ui-test.json"),e.ToString());Environment.ExitCode=1;}finally{Shutdown();}
    }
    private async Task V0810FinalCheck()
    {
        try{
            ark!.Preview(store.Value.ArkProfiles[0]);ark.SetSuppressed(true);ark.Preview(store.Value.ArkProfiles[0]);
            center??=MakeCenter();ball.SetVisible(false);var watch=System.Diagnostics.Stopwatch.StartNew();center.ShowPanel(ball.Center);center.CheckImmediateState();long firstStateMs=watch.ElapsedMilliseconds;
            await Task.Delay(400);await center.CheckV0810Async(()=>CaptureUi(center,"center-battery-v0810"));ark.CheckImportedProfile();
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0810-final-check.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",FirstKnownStateMilliseconds=firstStateMs,Checks="initial known state applied synchronously; battery screenshot after composition; imported Ark leaves old preview",Timestamp=DateTimeOffset.Now}));
        }catch(Exception e){Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0810-final-check.json"),e.ToString());Environment.ExitCode=1;}finally{Shutdown();}
    }
    private async Task V0810SmokeTest()
    {
        try{
            ShowSettings();await Task.Delay(700);await settings!.CheckV0810Async(()=>CaptureUi(settings,"dial-settings-v0810"));
            settings.ShowPageForCapture(0);await Task.Delay(120);CaptureUi(settings,"settings-transfer-v0810");settings.AppWindow.Hide();
            EnsureDial().CheckToolBindings();ball.SetVisible(false);ark!.SetSuppressed(true);
            center??=MakeCenter();systemInitialization??=system.InitializeAsync();await center.CheckRevealAsync(ball.Center);
            center.ShowPanel(ball.Center);await Task.Delay(400);ball.SetVisible(false);await center.CheckV0810Async(()=>CaptureUi(center,"center-v0810"));center.HidePanel();await Task.Delay(300);
            await Execute(GestureAction.BuiltIn("Overview"));await Task.Delay(450);if(overview?.SystemBackdrop is not PanelBackdrop)throw new InvalidOperationException("后台未使用系统亚克力。");CaptureUi(overview,"overview-v0810");overview.Hide();
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0810-ui-test.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Checks="Dial per-tool center and rotation dispatch; three appearance editors; modifier buttons; settings import launcher sync; full client frame; four direction reveals; smaller centered battery fixture; shared acrylic overview; media module removed",Timestamp=DateTimeOffset.Now}));
        }catch(Exception e){Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v0810-ui-test.json"),e.ToString());Environment.ExitCode=1;}finally{Shutdown();}
    }
    private async Task V088SmokeTest()
    {
        try {
            ShowSettings(); await Task.Delay(800); ark!.SetSuppressed(true); ball.SetVisible(false);
            if(!Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--thumbnail-only"))await Ui.CheckExePickerAsync(settings!);
            if(Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--picker-only")){File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v088-picker-test.json"),"PASS: native owned EXE picker returned selected notepad.exe path; no application launched.");return;}
            var handle=Ui.Handle(settings!);
            if(!WindowCatalog.Read().Exists(w=>w.Handle==handle))throw new InvalidOperationException("设置窗口未进入任务列表。");
            var preview=await WindowPreview.LoadAsync(handle,System.Threading.CancellationToken.None);
            if(preview is not Microsoft.UI.Xaml.Media.Imaging.RenderTargetBitmap bitmap || bitmap.PixelWidth==0)throw new InvalidOperationException("设置窗口缩略图为空。");
            if(Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--thumbnail-only")){File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v088-thumbnail-test.json"),"PASS: own settings task and shared asynchronous thumbnail capture.");return;}
            settings!.AppWindow.Hide();center??=MakeCenter();await center.CheckRevealAsync(ball.Center,true);
            using(var hint=new CenterHint()){hint.Show(new GestureAction{Label="系统触摸板",Icon="\uEFA5"},ball.Center,2);await Task.Delay(250);}
            File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v088-targeted-test.json"),System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Checks="Owned native EXE picker and selected path; own settings catalog and XAML thumbnail; horizontal stable-size reveal, cancellation and commit",Timestamp=DateTimeOffset.Now}));
        } catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v088-targeted-test.json"),error.ToString());Environment.ExitCode=1;}finally{Shutdown();}
    }
    private async Task V087SmokeTest()
    {
        try{
            bool remainingOnly=Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--remaining-only");bool launcherOnly=remainingOnly||Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--launcher-only");
            if(!launcherOnly){ShowSettings();await Task.Delay(600);ark!.SetSuppressed(true);ball.SetVisible(false);
            await settings!.CheckGestureEditorAsync(()=>CaptureUi(settings,"custom-gesture-v087"));}
            settings?.AppWindow.Hide();center??=MakeCenter();center.ShowPanel(ball.Center);await Task.Delay(600);
            if(!remainingOnly){await center.CheckV087LaunchersAsync();await center.CheckArtworkAsync(()=>CaptureUi(center,"media-v087"));}await center.CheckBatchPickerAsync();
            center.HidePanel();await Task.Delay(350);if(!remainingOnly)await EnsureDial().CheckAsync();
            using(var hint=new CenterHint()){hint.Show(new GestureAction{Label="工具一"},ball.Center,2,rectangle:true);await Task.Delay(200);hint.Show(new GestureAction{Label="工具二"},ball.Center,2,rectangle:true);await Task.Delay(200);}
            store.Value.MultiTouch.EdgeEnabled=true;store.Value.EdgeGestures[2]=GestureAction.BuiltIn("Overview");
            await edgeGesture!.CheckBottomIndicatorAsync();
            var area=Win32.Monitor(ball.Center).rcMonitor;var origin=new Win32.POINT(area.Left+area.Width/2,area.Bottom-1);
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Begin,origin,0,0));HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Update,origin,80,0));HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.End,origin,80,0));await Task.Delay(400);if(overview?.IsOpen==true)throw new InvalidOperationException("低模糊度松手未关闭。");
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Begin,origin,0,0));HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Update,origin,110,0));await Task.Delay(150);CaptureUi(overview!,"overview-progress-v087");HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.End,origin,110,0));await Task.Delay(400);if(overview?.IsOpen!=true)throw new InvalidOperationException("短行程没有保留列表。");overview.Hide();await Task.Delay(350);
            SmokeReportMetadata.Write(AppContext.BaseDirectory,"v087-targeted-test.json",AppVersion.Current,new{Result="PASS",RetainedChecks=launcherOnly?"Earlier pass: two-finger paths; launcher order; media fixture; Dial selection":"",Checks="Multi-select picker/search retention; 3-second indicator; scrolling hint; bottom short-distance blur commit; recognize-only route retained",Camera="Hardware not exercised",PhysicalGlobalTouch="ARM64 device retest required",Timestamp=DateTimeOffset.Now});
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v087-targeted-test.json"),error.ToString());Environment.ExitCode=1;}finally{Shutdown();}
    }
    private async Task V086SmokeTest()
    {
        // Target only the remaining changed surfaces. Earlier passing checks are retained.
        try{
            ShowSettings();await Task.Delay(500);ark!.SetSuppressed(true);ball.SetVisible(false);
            await settings!.CheckGestureEditorAsync(()=>CaptureUi(settings,"custom-gesture-v086"));
            center??=MakeCenter();center.ShowPanel(ball.Center);await Task.Delay(500);
            await center.CheckArtworkAsync(()=>CaptureUi(center,"media-artwork-v086"));
            SmokeReportMetadata.Write(AppContext.BaseDirectory,"v086-targeted-test.json",AppVersion.Current,new{Result="PASS",GestureDrawing="PASS (two simultaneous injected contacts drawn on settings canvas, saved template)",MediaArtwork="PASS (decoded fixture stream and current rounded artwork layout)",SystemThreeFourFinger="NOT RUN: Windows reserves these gestures while its setting is enabled",Timestamp=DateTimeOffset.Now});
        }catch(Exception error){Log(error);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"v086-targeted-test.json"),error.ToString());Environment.ExitCode=1;}
        finally{Shutdown();}
    }
    private async Task SmokeTest()
    {
        try
        {
            var cold = System.Diagnostics.Process.GetCurrentProcess();
            long coldWorkingSet = cold.WorkingSet64 / 1048576, coldPrivate = cold.PrivateMemorySize64 / 1048576;
            string minimizedPreviewProbe=await DwmPreviewProbe.CheckAsync();
            await TaskGroupProbe.CheckAsync();
            await ball.CheckGestureTransitionsAsync();
            await ark!.CheckAsync();
            center??=MakeCenter();await center.CheckRevealAsync(ball.Center);await CheckGestureSummonAsync();await EnsureDial().CheckAsync();
            var sourceArea=Win32.Monitor(ball.Center).rcWork;var dialSource=new Win32.POINT(sourceArea.Right-90,(sourceArea.Top+sourceArea.Bottom)/2);
            await Execute(GestureAction.BuiltIn("Stage"),dialSource);await Task.Delay(350);
            if(switcher?.EntryEdge!=EdgeKind.Right)throw new InvalidOperationException("台前调度没有跟随 Dial 来源。");switcher.Hide();await Task.Delay(350);
            ark!.SetSuppressed(true);ball.SetVisible(false);ShowSettings(); await Task.Delay(1000);ark!.SetSuppressed(true);ball.SetVisible(false);settings!.CheckNavigation();await settings.CheckDiagnosticsAsync();await settings.CheckGestureEditorAsync(()=>CaptureUi(settings,"custom-gesture-v086"));await settings.CheckV083Async();await settings.CheckDialEditorAsync();edgeGesture!.CheckHitAreas();CaptureUi(settings!,"settings-v081");settings!.ShowPageForCapture(4,0);await Task.Delay(300);CaptureUi(settings!,"settings-multitouch-v084");
            settings.ShowPageForCapture(1,1);await Task.Delay(250);CaptureUi(settings,"wheel-settings-v081");
            settings.ShowPageForCapture(2,1);await Task.Delay(250);CaptureUi(settings,"bubble-settings-v081");
            settings.ShowPageForCapture(3);await Task.Delay(250);CaptureUi(settings,"dial-style-v082");settings.ShowPageForCapture(3,1);await Task.Delay(1000);CaptureUi(settings,"dial-tools-v082");
            settings.ShowPageForCapture(4,1);await Task.Delay(250);CaptureUi(settings,"edge-settings-v082");
            settings.ShowPageForCapture(0);settings.DarkCapture(true);await Task.Delay(200);CaptureUi(settings,"settings-dark-v081");settings.DarkCapture(false);
            if (Array.Exists(Environment.GetCommandLineArgs(), x => x == "--material-ui-test"))
            {
                var gradient = new Microsoft.UI.Xaml.Media.LinearGradientBrush { StartPoint = new Windows.Foundation.Point(0,0), EndPoint = new Windows.Foundation.Point(0,1) };
                gradient.GradientStops.Add(new Microsoft.UI.Xaml.Media.GradientStop { Color = Windows.UI.Color.FromArgb(255, 0, 160, 255), Offset = 0 });
                gradient.GradientStops.Add(new Microsoft.UI.Xaml.Media.GradientStop { Color = Windows.UI.Color.FromArgb(255, 255, 220, 40), Offset = .5 });
                gradient.GradientStops.Add(new Microsoft.UI.Xaml.Media.GradientStop { Color = Windows.UI.Color.FromArgb(255, 235, 40, 130), Offset = 1 });
                var fullscreenHost=Ui.EnsureHostKeeper();fullscreenHost.Content = new Grid { Background = gradient }; var r = Win32.Monitor(ball.Center).rcMonitor;
                fullscreenHost.AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(r.Left, r.Top, r.Width, r.Height)); fullscreenHost.Activate();
            }
            await ShowCenter(); await Task.Delay(500); CaptureUi(center!,"control-center-v081");await center!.CheckArtworkAsync(()=>CaptureUi(center,"media-artwork-v086")); File.WriteAllText(Path.Combine(AppContext.BaseDirectory, "backdrop-test.txt"), center!.BackdropDiagnostics); await Task.Delay(Array.Exists(Environment.GetCommandLineArgs(), x => x == "--ui-test") ? 600000 : 2500);
            int wiredDeleteButtons = center?.WiredLauncherDeleteButtons ?? 0, loadedIcons = center?.LoadedLauncherIcons ?? 0;
            if (wiredDeleteButtons != store.Value.Launchers.Count) throw new InvalidOperationException($"快捷启动删除按钮未正确连接：{wiredDeleteButtons}/{store.Value.Launchers.Count}，面板打开={center?.IsOpen}。");
            if (center?.UsesContinuousScrolling != true) throw new InvalidOperationException("快捷启动未启用连续滚动。");
            center.CheckLauncherHighlight();
            await center.CheckLauncherScrollingAsync();
            await center.CheckThemeChangesAsync();
            for (int cycle = 0; cycle < 3; cycle++) { center.HidePanel(); await Task.Delay(350); await ShowCenter(); await Task.Delay(350); }
            var installed = await InstalledApps.LoadAsync().WaitAsync(TimeSpan.FromSeconds(30));
            if (installed.Count == 0) throw new InvalidOperationException("未读取到已安装应用。");
            var writer = new ZXing.BarcodeWriterPixelData { Format = ZXing.BarcodeFormat.QR_CODE, Options = new ZXing.Common.EncodingOptions { Width = 256, Height = 256, Margin = 4 } };
            var qr = writer.Write("https://example.com/touch-assistant-v03");
            if (QrDecoder.Decode(qr.Pixels, qr.Width, qr.Height) != "https://example.com/touch-assistant-v03") throw new InvalidOperationException("二维码识别回归失败。");
            center?.HidePanel(); await Task.Delay(400);
            switcher ??= new StageSwitcherWindow() { IgnoreExternalDismissal = isSmokeTest }; switcher.Show(ball.Center); await Task.Delay(Array.Exists(Environment.GetCommandLineArgs(), x => x == "--stage-ui-test") ? 60000 : 600); switcher.Hide();
            await Task.Delay(250);
            var display = Win32.Monitor(ball.Center).rcMonitor;
            var topOrigin = new Win32.POINT(display.Right - 50, display.Top);
            HandleEdgeSwipe(new(EdgeKind.TopRight, EdgePhase.Begin, topOrigin, 0, 0));
            HandleEdgeSwipe(new(EdgeKind.TopRight, EdgePhase.Update, topOrigin, 240, .8));
            HandleEdgeSwipe(new(EdgeKind.TopRight, EdgePhase.End, topOrigin, 240, .8));
            await Task.Delay(300); if (center?.IsOpen != true) throw new InvalidOperationException("顶部手势展开失败。");
            center.HidePanel(); await Task.Delay(300);
            var bottomOrigin = new Win32.POINT((display.Left + display.Right) / 2, display.Bottom - 1);
            store.Value.EdgeGestures[2]=GestureAction.BuiltIn("Overview");store.Value.MultiTouch.EdgeEnabled=true;
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Begin,bottomOrigin,0,0));
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Update,bottomOrigin,47,0));
            if(bottomTaskbar||bottomCards)throw new InvalidOperationException("底部短滑误触发。");
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Update,bottomOrigin,48,0));
            if(!bottomTaskbar||bottomCards)throw new InvalidOperationException("底部任务栏阶段错误。");
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Update,bottomOrigin,160,0));
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.End,bottomOrigin,160,0));
            await Task.Delay(350);if(overview?.IsOpen!=true)throw new InvalidOperationException("底部第二阶段未打开卡片。");
            CaptureUi(overview,"overview-v081");overview.Hide();await Task.Delay(300);
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Begin,bottomOrigin,0,0));
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Update,bottomOrigin,160,0));
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Cancel,bottomOrigin,160,0));
            await Task.Delay(300);if(overview.IsOpen)throw new InvalidOperationException("底部取消未收起。");
            store.Value.MultiTouch.EdgeEnabled=false;
            HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Begin,bottomOrigin,0,0));HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.Update,bottomOrigin,200,0));HandleBottomSwipe(new(EdgeKind.Bottom,EdgePhase.End,bottomOrigin,200,0));
            if(overview.IsOpen)throw new InvalidOperationException("边缘开关关闭后仍然触发。");
            if(Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--touch-smoke"))await CheckTouchInput();else if(Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--panel-touch-smoke"))await CheckTouchInput(false);
            var process = System.Diagnostics.Process.GetCurrentProcess();
            SmokeReportMetadata.Write(AppContext.BaseDirectory,"smoke-test.json",AppVersion.Current,new { Result = "PASS", PanelTouchInput=Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--panel-touch-smoke"||a=="--touch-smoke")?"PASS":"NOT RUN", EdgeTouchInput=Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--touch-smoke")?"PASS":"NOT RUN", MinimizedPreviewProbe=minimizedPreviewProbe, TaskGroupRestore="PASS (owned windows; minimized, moved and closed member)", GlobalTouchCompatibility = "Recognize-only Raw Input; physical gestures NOT RUN", SettingsNavigation = "PASS (7 sidebar pages, subtabs, add app tab)", Ark = "PASS (stable windows, hold pin, suppression, deletion, fixed coordinates)", BottomEdgeStages = "PASS (48 DIP taskbar routing, 160 DIP cards, cancellation, switch off; actual Shell reveal not exercised)", ShakeToClose="PASS (ball, ark, dial)", DiagnosticExport="PASS (actual button, application summary and logs ZIP)", MediaArtwork="PASS (stream decode, displayed fixture); real media provider NOT RUN", Dial = "PASS (outer-ring double-tap enter/confirm, selection drag, hold/center menu, angular selection, two-finger drag, source position, virtualized editor)", Ball = new { ball.Center.X, ball.Center.Y }, WiredDeleteButtons = wiredDeleteButtons, LoadedIcons = loadedIcons, InstalledApps = installed.Count, ResolvedInstalledAppTargets=installed.FindAll(x=>x.MatchTarget.Length>0).Count, ContinuousScrolling = "PASS", LauncherHighlight = "PASS (exclusive, cleared)", CircleGestures = "PASS (hold, drag, icon rendering)", EdgeGestureRouting = "PASS (top, bottom, cancellation)", Architecture = System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture.ToString(), ThemeChanges = "PASS (8 transitions)", Backdrop = center?.BackdropDiagnostics, RotationLockSupported = ShellPreferences.Rotation.Supported, FlightModeReadable = system.FlightMode.HasValue, ColdWorkingSetMB = coldWorkingSet, ColdPrivateMB = coldPrivate, WorkingSetMB = process.WorkingSet64 / 1048576, PrivateMB = process.PrivateMemorySize64 / 1048576, Handles = process.HandleCount, Timestamp = DateTime.Now });
        }
        catch (Exception e) { Log(e); File.WriteAllText(Path.Combine(AppContext.BaseDirectory, "smoke-test.json"), e.ToString()); }
        Shutdown();
    }
    private async void Shutdown()
    {
        if(exiting)return;exiting=true;
        Task actionDrain=actionWork.Close();bool actionsClean=false;
        var evidence=Core.HostExitEvidence.ForCompatibilityHost();
        bool disposalClean=true;
        void Retire(string name,Action action){try{action();}catch(Exception error){disposalClean=false;Diagnostics.Error(error,"OriginalHost.Dispose."+name);}}
        void Check(string name,Func<bool> action){bool clean=false;try{clean=action();}catch(Exception error){Diagnostics.Error(error,"OriginalHost.Exit."+name);}evidence.Record(name,clean);Diagnostics.State("OriginalHost.Exit."+name,clean?"Confirmed":"Unconfirmed");}
        async Task CheckAsync(string name,Func<Task<bool>> action){bool clean=false;try{clean=await action();}catch(Exception error){Diagnostics.Error(error,"OriginalHost.Exit."+name);}evidence.Record(name,clean);Diagnostics.State("OriginalHost.Exit."+name,clean?"Confirmed":"Unconfirmed");}
        Retire("ModalAdmission",Ui.BeginHostExit);Retire("BackdropAdmission",Ui.BeginBackdropExit);Retire("QrCameraAdmission",QrScannerWindow.BeginHostExit);Retire("InstalledAppsAdmission",InstalledApps.BeginHostExit);Retire("LauncherIconsAdmission",LauncherIcons.BeginHostExit);
        Retire("TabletAdmission",()=>TabletButtons?.BeginHostExit());Retire("KeyboardAdmission",KeyboardInput.BeginHostExit);Retire("SystemAdmission",SystemControl.BeginHostExit);Retire("NativeInputAdmission",SystemInputControl.BeginHostExit);
        Retire("PreviewAdmission",WindowPreview.BeginHostExit);Retire("SnapshotAdmission",WindowSnapshot.BeginHostExit);Retire("AtriumAdmission",PanelAtriumBridge.BeginHostExit);
        Retire("ForegroundAdmission",ForegroundEvents.BeginHostExit);Retire("MouseAdmission",MousePassthrough.BeginHostExit);Retire("CaptureAdmission",Win32.BeginCaptureExit);
        Retire("OutsideAdmission",OutsideInteractionMonitor.BeginHostExit);Retire("OverlayAdmission",OverlayOrder.BeginHostExit);Retire("EdgeAppearanceAdmission",EdgeGesture.BeginHostExit);Retire("UrlAdmission",AppUrlBridge.BeginHostExit);
        Retire("InstallerExitRequest",()=>{installerExitSignal?.Dispose();installerExitSignal=null;});
        evidence.Record("Admissions",disposalClean);
        Retire("Subscriptions",()=>{
#if DEBUG
            if(!DesktopVisibility.DebugSkipSystemEvents)Microsoft.Win32.SystemEvents.SessionEnding-=SessionEnding;
#else
            Microsoft.Win32.SystemEvents.SessionEnding-=SessionEnding;
#endif

            TabletRuntime.Changed-=ApplyTabletMode;store.Changed-=RefreshTabletMode;DesktopVisibility.Changed-=SyncDesktopOverlays;});
        Retire("PanelTimer",()=>{panelCleanup?.Dispose();panelCleanup=null;demandTimer?.Dispose();demandTimer=null;TabletRuntime.EndDemand();});
        Check("PhysicalKeys",()=>physicalKeys?.StopForHostExit()??true);physicalKeys=null;
        Retire("DeviceAdmission",()=>physicalDevices?.Dispose());
        Retire("StatusBadge",()=>statusBadge?.Dispose());statusBadge=null;
        Retire("MouseJoystick",()=>mouseJoystick?.Dispose());Retire("RightMouseJoystick",()=>rightMouseJoystick?.Dispose());
        Retire("VirtualTouchpad",()=>virtualTouchpad?.Dispose());Retire("KeyboardRelease",KeyboardInput.ReleaseAll);
        Check("Desktop",DesktopVisibility.StopForHostExit);
        Retire("Gamepad",()=>gamepad?.Dispose());
        Retire("PreviewCache",WindowPreview.ClearCache);
        Retire("StatusHint",()=>statusHint?.Dispose());Retire("Dial",()=>dial?.Dispose());Check("SideEdgeRestore",()=>edgePolicy?.StopForHostExit()??(!File.Exists(Path.Combine(store.StorageDirectory,"side-edge-restore.json"))&&!File.Exists(Path.Combine(SettingsStore.DirectoryPath,"edge-policy-restore.txt"))));Retire("CaptionGuard",()=>captionGuard?.Dispose());
        Retire("Ark",()=>ark?.Dispose());Retire("EdgeGesture",()=>edgeGesture?.Dispose());Check("TaskbarRestore",()=>taskbarMode?.StopForHostExit()??(!File.Exists(Path.Combine(SettingsStore.DirectoryPath,"taskbar-restore.txt"))&&!File.Exists(Path.Combine(SettingsStore.DirectoryPath,"taskbar-reveal-restore.txt"))));
        Retire("Overview",()=>overview?.Close());Retire("Stage",()=>switcher?.Close());Retire("Scanner",()=>scanner?.Close());Retire("Tray",()=>tray?.Dispose());Retire("Ball",()=>ball?.Dispose());Retire("Accent",()=>accentTheme?.Dispose());
        Retire("System",system.Dispose);Retire("SettingsWindow",()=>settings?.Close());Retire("Center",()=>center?.Close());Retire("TrayWindow",()=>trayWindow?.Close());
        await CheckAsync("ModalUi",Ui.ConfirmHostExitAsync);
        await CheckAsync("QrCamera",QrScannerWindow.ConfirmHostExitAsync);
        await CheckAsync("InstalledApps",InstalledApps.ConfirmHostExitAsync);
        await CheckAsync("LauncherIcons",LauncherIcons.ConfirmHostExitAsync);
        await CheckAsync("NativeInput",SystemInputControl.ConfirmHostExitAsync);
        await CheckAsync("EdgeAppearance",EdgeGesture.ConfirmHostExitAsync);
        await CheckAsync("InputQueue",KeyboardInput.StopForHostExitAsync);
        await CheckAsync("InputLanguage",GamepadInputLanguage.ConfirmHostExitAsync);
        await CheckAsync("HostActions",async()=>{await actionDrain.WaitAsync(TimeSpan.FromSeconds(1));return actionsClean=!actionWork.Faulted;});
        await CheckAsync("PhysicalDevices",()=>physicalDevices?.ConfirmExitAsync()??Task.FromResult(true));
        if(TabletButtons is {} tablet){await CheckAsync("TabletButtons",tablet.DrainForHostExitAsync);Retire("TabletButtons",tablet.Dispose);}else evidence.Record("TabletButtons",true);
        await CheckAsync("System",SystemControl.ConfirmHostExitAsync);
        await CheckAsync("Preview",WindowPreview.ConfirmHostExitAsync);
        await CheckAsync("Snapshot",WindowSnapshot.ConfirmHostExitAsync);
        await CheckAsync("Atrium",PanelAtriumBridge.ConfirmHostExitAsync);
        Check("SideMouse",()=>SideEdgeMouseRelay.ReleaseConfirmed);
        Check("OutsideMonitors",OutsideInteractionMonitor.ConfirmHostExit);
        Check("MousePassthrough",MousePassthrough.ConfirmHostExit);
        Check("OverlayOrder",OverlayOrder.ConfirmHostExit);
        Check("Foreground",ForegroundEvents.ConfirmHostExit);
        Check("UrlBridge",AppUrlBridge.StopForHostExit);
        // Keep the dispatcher/keeper alive while pending backdrop disconnects retire.
        await CheckAsync("Backdrops",Ui.ConfirmBackdropExitAsync);
        Retire("Keeper",Ui.CloseHostKeeper);Retire("AppIcon",Ui.ReleaseAppIcon);
        evidence.Record("Disposal",disposalClean);
        Check("OwnedWindows",Win32.ConfirmOwnedWindowsReleased);
        Check("GraphicsRelease",()=>Win32.GraphicsReleaseConfirmed);
        Check("InputDesktopHandles",()=>InputDesktopState.ReleaseConfirmed);
        Check("PadCursor",()=>VirtualTouchpad.CursorReleaseConfirmed);
        Check("MouseCapture",Win32.ConfirmCaptureExit);
        Check("LifecycleWaits",()=> (supervisedHost?.StopForHostExit()??true)&&!Core.RegisteredOneShot.RetirementFault);
        // Require actual external state readback in addition to all resource-specific cleanup.
        // The successor independently checks named owners/writer/journals after OS exit.
        if(supervisedHost!=null||residentHandoff)Check("RemainingExternalProof",OriginalHostLifecycle.ConfirmPreExitReadback);
        // Close write admission, but keep the actual exclusive writer alive
        // through OS teardown if any required external proof is missing.
        if(supervisedHost!=null||residentHandoff){
            Check("SettingsWrites",()=>store.CloseWrites());
            if(evidence.ConfirmedExcept("Settings","EdgeInputOwner","Instance"))Check("Settings",()=>store.StopForHostExit(requireOwner:true));
        }else{
            bool settingsClean=false;Check("SettingsWrites",()=>settingsClean=store.StopForHostExit());
            evidence.Record("Settings",settingsClean);
        }
        // Keep exclusive guards alive until OS process teardown on incomplete proof.
        // A failed input drain must not admit another input owner prematurely.
        if((supervisedHost!=null||residentHandoff)&&evidence.ConfirmedExcept("EdgeInputOwner","Instance")){
            Check("EdgeInputOwner",()=>{if(edgeInputOwner==null)return false;var handle=edgeInputOwner.SafeWaitHandle;edgeInputOwner.Dispose();edgeInputOwner=null;return handle.IsClosed;});
            if(evidence.ConfirmedExcept("Instance"))Check("Instance",()=>{var owner=instance;var handle=owner.SafeWaitHandle;owner.ReleaseMutex();owner.Dispose();return handle.IsClosed;});
        }else if(supervisedHost==null&&!residentHandoff){
            // Ordinary host keeps its input reservation until process teardown, as before.
            Check("Instance",()=>{if(Core.RegisteredOneShot.RetirementFault||!actionsClean)return false;instance.Dispose();return true;});
        }
        // Ordinary non-handoff exits do not claim the trusted handoff readback.
        // The successor must independently prove OS process termination and owner release.
        // Failed or missing evidence prevents the clean ACK.
        Diagnostics.State("OriginalHost.ExitEvidence",evidence.Describe());
        Diagnostics.State("OriginalHost.ExitAggregate",supervisedHost!=null||residentHandoff?(evidence.Confirmed?"Confirmed":"Unconfirmed"):(evidence.ConfirmedExcept("EdgeInputOwner","RemainingExternalProof")?"OrdinaryCleanupConfirmed":"OrdinaryCleanupUnconfirmed"));
        if(supervisedHost!=null){bool ack=false;try{ack=supervisedHost.Acknowledge(evidence);}catch(Exception error){Diagnostics.Error(error,"OriginalHost.Acknowledge");}if(!ack)Environment.ExitCode=4;}
        if(residentHandoff&&!OriginalHostLifecycle.CompleteResidentHandoff(evidence))Environment.ExitCode=4;
        Exit();
    }
    private static void CaptureUi(Window window,string name)
    {
        if(!Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--capture-ui"))return;
        if(!Win32.GetWindowRect(Ui.Handle(window),out var rect))return;
        using var bitmap=new System.Drawing.Bitmap(rect.Width,rect.Height);using var graphics=System.Drawing.Graphics.FromImage(bitmap);graphics.CopyFromScreen(rect.Left,rect.Top,0,0,new System.Drawing.Size(rect.Width,rect.Height));bitmap.Save(Path.Combine(AppContext.BaseDirectory,name+".png"));
    }
    private static void CaptureScreen(string name)
    {
        if(!Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--capture-ui"))return;
        var monitor=Win32.Monitor(new Win32.POINT(0,0)).rcMonitor;
        using var bitmap=new System.Drawing.Bitmap(monitor.Width,monitor.Height);using var graphics=System.Drawing.Graphics.FromImage(bitmap);graphics.CopyFromScreen(monitor.Left,monitor.Top,0,0,new System.Drawing.Size(monitor.Width,monitor.Height));bitmap.Save(Path.Combine(AppContext.BaseDirectory,name+".png"));
    }
    private static void CaptureArea(Window window,string name,int pad)
    {
        if(!Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--capture-ui"))return;
        if(!Win32.GetWindowRect(Ui.Handle(window),out var rect))return;
        using var bitmap=new System.Drawing.Bitmap(rect.Width+pad*2,rect.Height+pad*2);using var graphics=System.Drawing.Graphics.FromImage(bitmap);graphics.CopyFromScreen(rect.Left-pad,rect.Top-pad,0,0,bitmap.Size);bitmap.Save(Path.Combine(AppContext.BaseDirectory,name+".png"));
    }
    private async Task PreviewProbeTest(){try{File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"preview-probe.txt"),await DwmPreviewProbe.CheckAsync());}catch(Exception error){File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"preview-probe.txt"),error.ToString());}finally{Shutdown();}}
    private async Task EdgeSmokeTest()
    {
        if(Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--thin-edge-smoke")){
            try{
                store.Value.TopEdgeInset=24;
                foreach(var edge in new[]{EdgeKind.TopLeft,EdgeKind.TopRight})store.Value.EdgeGestures[(int)edge]=GestureAction.BuiltIn("ControlCenter");
                store.Save();await Task.Delay(1100);
                for(int repeat=0;repeat<2;repeat++){
                    store.Value.TopEdgeWidthPercent=repeat==0?100d/3:25;
                    store.Value.TopEdgeHeight=repeat==0?2:8;store.Value.TopEdgeOpacity=repeat==0?.01:.25;store.Save();await Task.Delay(200);
                    edgeGesture!.CheckTopConfiguration();
                    foreach(var edge in new[]{EdgeKind.TopLeft,EdgeKind.TopRight}){
                    var p=edgeGesture!.TestPoint(edge,ball.Center);await TouchSmoke.Swipe(p,new(p.X,p.Y+(int)(240*Win32.Scale(p))));
                    if(center?.IsOpen!=true)throw new InvalidOperationException($"Thin strip: {edge}, repeat={repeat}, inset=24 DIP did not open.");
                    center.HidePanel();await Task.Delay(350);
                    }
                }
                File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"thin-edge-smoke.txt"),$"PASS {DateTime.Now:O}: production strips, inset=24 DIP; default and custom width/height/opacity, left/right input; true outer-edge input NOT verified.");
            }catch(Exception e){Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"thin-edge-smoke.txt"),e.ToString());}finally{Shutdown();}return;
        }
        if(Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--edge-diagnostics")){
            try{
                var report=new System.Text.StringBuilder();
                bool thin=Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--thin-edge-diagnostics");
                var variants=thin?new[]{(0,1,(byte)3),(0,2,(byte)3),(24,1,(byte)3),(24,2,(byte)3)}:new[]{(0,12,(byte)3),(4,12,(byte)3),(8,12,(byte)3),(12,12,(byte)3),(16,12,(byte)3),(20,12,(byte)3),(24,12,(byte)3)};
                foreach(var edge in thin?new[]{EdgeKind.TopLeft,EdgeKind.TopRight}:new[]{EdgeKind.TopLeft}){
                    store.Value.EdgeGestures[(int)edge]=GestureAction.BuiltIn("ControlCenter");store.Save();
                    foreach(var variant in variants){
                        edgeGesture!.ConfigureDiagnostic(edge,variant.Item1,variant.Item2,variant.Item3);await Task.Delay(250);
                        var p=edgeGesture.TestPoint(edge,ball.Center);await TouchSmoke.Swipe(p,new(p.X,p.Y+240));
                        report.AppendLine($"{edge} inset,height,alpha={variant}; point={p.X},{p.Y}; scale={Win32.Scale(p)}: open={center?.IsOpen==true}");center?.HidePanel();await Task.Delay(350);
                    }
                }
                File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"edge-diagnostics.txt"),report.ToString());
            }catch(Exception e){Log(e);File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"edge-diagnostics.txt"),e.ToString());}finally{Shutdown();}return;
        }
        try { await Task.Delay(500); await CheckEdgeTouchInput(); File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"edge-smoke.txt"),"PASS "+DateTime.Now.ToString("O")); }
        catch(Exception error){File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"edge-smoke.txt"),error.ToString());}
        finally { Shutdown(); }
    }
    private async Task CheckEdgeTouchInput()
    {
        SystemControl.SendKeys(new[]{0x1B});await Task.Delay(350);
        var edgeResults=new System.Collections.Generic.List<string>();
        foreach(var edge in new[]{EdgeKind.TopLeft,EdgeKind.TopRight,EdgeKind.Left,EdgeKind.Right}){
            store.Value.EdgeGestures[(int)edge]=GestureAction.BuiltIn("ControlCenter");store.Save();await Task.Delay(200);
            var point=edgeGesture!.TestPoint(edge,ball.Center);int distance=(int)(240*Win32.Scale(point));
            var end=edge==EdgeKind.Left?new Win32.POINT(point.X+distance,point.Y):edge==EdgeKind.Right?new Win32.POINT(point.X-distance,point.Y):new Win32.POINT(point.X,point.Y+distance);
            await TouchSmoke.Swipe(point,end);
            edgeResults.Add($"{edge}: {(center?.IsOpen==true?"PASS":"FAIL (no open panel)")}");
            File.WriteAllLines(Path.Combine(AppContext.BaseDirectory,"edge-results-v084.txt"),edgeResults);
            center?.HidePanel();await Task.Delay(350);
        }
        SystemControl.SendKeys(new[]{0x1B});await Task.Delay(350);
        if(edgeResults.Exists(line=>line.Contains("FAIL")))throw new InvalidOperationException(string.Join("; ",edgeResults));
        store.Value.EdgeGestures[2]=GestureAction.BuiltIn("Overview");store.Save();await Task.Delay(400);
        var bottom=edgeGesture!.TestPoint(EdgeKind.Bottom,ball.Center);edgeGesture.CheckHitAreas();
        await TouchSmoke.Swipe(bottom,new(bottom.X,bottom.Y-(int)(240*Win32.Scale(bottom))));
        if(overview?.IsOpen!=true)throw new InvalidOperationException("指示横条上的上滑未打开任务列表。");
        overview.Hide();await Task.Delay(400);
        bottom=edgeGesture.TestPoint(EdgeKind.Bottom,ball.Center);var display=Win32.Monitor(bottom).rcMonitor;
        await TouchSmoke.Swipe(bottom,new(bottom.X,display.Top+display.Height/5));
        if(!overview.IsOpen)throw new InvalidOperationException("长距离上滑未保持任务卡片。");
    }
    private async Task CheckTouchInput(bool includeEdges=true)
    {
        foreach(var direction in new[]{(X:1,Y:0),(X:-1,Y:0),(X:0,Y:1),(X:0,Y:-1)}){
            center!.HidePanel();await Task.Delay(300);center.ShowPanel(ball.Center);await Task.Delay(400);Win32.GetWindowRect(Ui.Handle(center!),out var bounds);
            var start=new Win32.POINT(bounds.Left+bounds.Width/2,bounds.Top+(int)(110*Win32.Scale(ball.Center)));
            int travel=(int)(90*Win32.Scale(ball.Center));await TouchSmoke.Swipe(start,new(start.X+direction.X*travel,start.Y+direction.Y*travel));
            if(center!.IsOpen)throw new InvalidOperationException($"触摸输入：控制中心未按方向 {direction} 收起。");
        }
        foreach(var side in new[]{EdgeKind.Left,EdgeKind.Right}){
            (switcher??=MakeSwitcher(false)).Show(ball.Center,direction:side);await Task.Delay(400);Win32.GetWindowRect(Ui.Handle(switcher),out var stageBounds);
            var stagePoint=new Win32.POINT(side==EdgeKind.Left?stageBounds.Right-40:stageBounds.Left+40,stageBounds.Top+100);
            await TouchSmoke.Swipe(stagePoint,new(stagePoint.X+(side==EdgeKind.Left?-100:100),stagePoint.Y+220));
            if(!switcher.IsOpen)throw new InvalidOperationException("台前调度纵向滚动误收起。");
            await TouchSmoke.Swipe(stagePoint,new(stagePoint.X+(side==EdgeKind.Left?-160:160),stagePoint.Y));if(switcher.IsOpen)throw new InvalidOperationException($"触摸输入：台前调度 {side} 滑动收起失败。");await Task.Delay(300);
        }
        (overview??=MakeSwitcher(true)).Show(ball.Center);await Task.Delay(450);overview.EnsureScrollTestCards();await Task.Delay(100);var p=overview.CardPoint();double before=overview.HorizontalOffset;await TouchSmoke.Swipe(p,new(p.X-200,p.Y));if(overview.HorizontalOffset<=before)throw new InvalidOperationException("触摸输入：卡片上的横向拖动未带动列表。");
        Win32.GetWindowRect(Ui.Handle(overview),out var overviewBounds);p=new(overviewBounds.Left+overviewBounds.Width/2,overviewBounds.Top+60);await TouchSmoke.Swipe(p,new(p.X,p.Y+160));if(overview.IsOpen)throw new InvalidOperationException("触摸输入：任务列表空白处下滑未收起。");
        if(includeEdges)await CheckEdgeTouchInput();
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"touch-smoke.txt"),$"PASS: control center four directions; stage left/right; horizontal card drag; overview blank down; edges={(includeEdges?"PASS":"NOT RUN")}. {DateTime.Now:O}");
    }
}







