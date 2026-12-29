using System;
using System.Runtime.InteropServices;
using TouchAssistant.Core;
using TouchAssistant.Services;
namespace TouchAssistant.Native;
// A separate ordinary-host feature gate. This does not change desktop
// authorization, Store entitlement, or the persisted feature bindings.
internal static class TabletRuntime
{
    [DllImport("user32")]static extern int GetSystemMetrics(int index);
    [DllImport("PowrProf.dll")]static extern int PowerDeterminePlatformRoleEx(uint version);
    // Firmware platform role is stable for this boot. A fixed desktop can
    // report integrated touch and slate=0 without being a tablet.
    private static readonly int platformRole=PowerDeterminePlatformRoleEx(2);
    private static volatile bool paused;
    private static bool manualWake;
    private static int wakePosture;
    internal static void BeginManualWake(){manualWake=true;wakePosture=TabletModePolicy.PostureKey(GetSystemMetrics(94),GetSystemMetrics(0x2003),platformRole);}
    internal static void EndManualWake(){manualWake=false;}
    private static volatile bool onDemand; private static bool demandChanged;
    private static volatile int features;
    internal static bool OnDemand=>onDemand;
    internal static bool InputPaused=>paused||onDemand;
    private static int Mask(string command)=>command switch{"BallToggle"=>1,"ArkToggle"=>2,"Touchpad"=>4,"Gamepad"=>8,_=>0};
    internal static bool FeatureEnabled(string command,bool configured)=>onDemand?(features&Mask(command))!=0:configured;
    internal static bool AnyDemandOverlay=>features!=0;
    internal static bool ToggleDemandOverlay(string command){
        if(!onDemand||Mask(command)==0)return false;
        features^=Mask(command);return true;
    }
    internal static bool CloseDemandOverlay(string command){
        if(!onDemand)return false;
        features&=~Mask(command);return true;
    }
    internal static void BeginDemand(){if(onDemand)return;onDemand=true;features=0;demandChanged=true;BeginManualWake();}
    internal static void EndDemand(){if(onDemand)demandChanged=true;onDemand=false;features=0;EndManualWake();}
    internal static bool Paused=>paused;
    internal static bool WantsCore(bool tabletOnly)=>TabletModePolicy.Paused(tabletOnly,GetSystemMetrics(94),GetSystemMetrics(0x2003),platformRole);
    internal static event Action? Changed;
    internal static void Refresh(bool tabletOnly){
        int digitizer=GetSystemMetrics(94),slate=GetSystemMetrics(0x2003);
        if(manualWake&&!TabletModePolicy.RetainManualWake(tabletOnly,wakePosture,TabletModePolicy.PostureKey(digitizer,slate,platformRole)))manualWake=false;
        bool next=TabletModePolicy.Paused(tabletOnly&&!manualWake,digitizer,slate,platformRole);
        bool visibilityChanged=demandChanged;demandChanged=false;if(paused==next&&!visibilityChanged)return;
        paused=next;
        Diagnostics.State("TabletRuntime",$"Paused={next}; Digitizer={digitizer}; Slate={slate}; PlatformRole={platformRole}");
        Changed?.Invoke();
    }
}