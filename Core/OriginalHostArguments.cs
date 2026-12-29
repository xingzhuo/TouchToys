using System;
using System.Globalization;
using System.Collections.Generic;
using System.Runtime.InteropServices;
namespace TouchAssistant.Core;
internal enum NativeUiAcceptanceKind { None,Rejected,Settings,Center,Stage,Ball,Dial,Touchpad,Ark,Gamepad }
internal static class OriginalHostArguments {
    internal const string NativeUiPrefix="--native-ui-";
    // Reserved test entry points never fall through to the ordinary resident.
    // The historical five-role glass experiments belong only to the isolated
    // HybridAcceptanceOnly companion, not the original production host.
    internal static NativeUiAcceptanceKind NativeUiAcceptance(string[] args,bool hybrid,out bool sharedOnly){
        sharedOnly=false;
        bool reserved=false;
        foreach(var arg in args)if(arg.StartsWith(NativeUiPrefix,StringComparison.OrdinalIgnoreCase)){reserved=true;break;}
        if(!reserved)return hybrid?NativeUiAcceptanceKind.Rejected:NativeUiAcceptanceKind.None;
        if(args.Length!=1)return NativeUiAcceptanceKind.Rejected;
        var value=args[0];
        var panel=value switch{
            "--native-ui-settings-test"=>NativeUiAcceptanceKind.Settings,
            "--native-ui-center-test"=>NativeUiAcceptanceKind.Center,
            "--native-ui-stage-test"=>NativeUiAcceptanceKind.Stage,
            _=>NativeUiAcceptanceKind.Rejected
        };
        if(panel!=NativeUiAcceptanceKind.Rejected)return panel;
        if(!hybrid)return NativeUiAcceptanceKind.Rejected;
        bool shared=value.EndsWith("-shared-test",StringComparison.Ordinal);
        if(shared)value=value.Substring(0,value.Length-"-shared-test".Length)+"-test";
        var role=value switch{
            "--native-ui-ball-test"=>NativeUiAcceptanceKind.Ball,
            "--native-ui-dial-test"=>NativeUiAcceptanceKind.Dial,
            "--native-ui-pad-test"=>NativeUiAcceptanceKind.Touchpad,
            "--native-ui-ark-test"=>NativeUiAcceptanceKind.Ark,
            "--native-ui-gamepad-test"=>NativeUiAcceptanceKind.Gamepad,
            _=>NativeUiAcceptanceKind.Rejected
        };
        sharedOnly=shared&&role!=NativeUiAcceptanceKind.Rejected;
        return role;
    }
    internal const string StartupFlag="--startup";
    internal const string SettingsOnlyFlag="--settings-only";
    internal static bool IsSettingsOnly(string[] args,bool startupActivation)=>!startupActivation&&args.Length==1&&args[0]==SettingsOnlyFlag;
    internal const string StartupBrokerReentryFlag="--startup-broker-reentry";
    internal static bool IsStartupBrokerReentry(string[] args)=>args.Length==1&&args[0]==StartupBrokerReentryFlag;
    internal static bool IsStartup(string[] args)=>args.Length==1&&(args[0]==StartupFlag||IsStartupBrokerReentry(args));
    // One finite retry sequence per background startup, at most 60 seconds
    // before the normal fallback. The startup route does not broker UIAccess.
    internal static int StartupAdmissionDelay(int attempt)=>attempt switch{
        0=>1000,1=>2000,2=>4000,3=>8000,4=>15000,5=>30000,_=>0
    };
    internal const string Flag="--native-supervisor-original";
    internal const string DetachedFlag="--native-after-core";
    internal const string EnteredTabletModeFlag="--entered-tablet-mode";
    internal const string ColdCoreStartFlag="--cold-core-start";
    internal static bool TryParseDetached(string[] args,out nint[] handles,out bool openSettings)=>TryParseDetached(args,out handles,out openSettings,out _);
    internal static bool TryParseDetached(string[] args,out nint[] handles,out bool openSettings,out bool manualWake){
        handles=Array.Empty<nint>();openSettings=false;manualWake=false;
        if(args.Length<5||args[0]!=DetachedFlag)return false;
        if(args[args.Length-1]=="--settings"){openSettings=true;args=args[..^1];}
        if(args.Length>0&&(args[args.Length-1]=="--manual-wake"||args[args.Length-1]=="--url-wake")){manualWake=true;args=args[..^1];}
        else if(args.Length>0&&(args[args.Length-1]==EnteredTabletModeFlag||args[args.Length-1]==ColdCoreStartFlag)){args=args[..^1];}
        if(args.Length==5){
            var distinct=new HashSet<ulong>();var result=new nint[4];
            ulong max=IntPtr.Size==8?ulong.MaxValue:uint.MaxValue;
            for(int i=0;i<4;i++){
                var text=args[i+1];if(text.Length==0)return false;
                foreach(char c in text)if(c<'0'||c>'9')return false;
                if(!ulong.TryParse(text,NumberStyles.None,CultureInfo.InvariantCulture,out var value)||value==0||value>=max||!distinct.Add(value))return false;
                result[i]=unchecked((nint)value);
            }
            handles=result;return true;
        }
        if(args.Length!=9||args[1]!=DuplicateHandlesFlag||args[7]!="0"||args[8]!="0")return false;
        var normalized=(string[])args.Clone();normalized[0]=Flag;
        // The duplicated transport must come from the verified Core parent.
        // Parsing only proves handle transport; native admission still verifies
        // signed image, same logon, non-elevated roles and clean predecessor exit.
        if(!TryParse(normalized,out var all,out var lease))return false;
        if(lease!=0||all[4]!=0){foreach(var h in all)if(h!=0)CloseHandle(h);if(lease!=0)CloseHandle(lease);return false;}
        handles=all[..4];return true;
    }
    internal static bool IsOrdinaryActivation(string[] args,string? uri,string? launchArguments){
        bool validUri=uri!=null&&Uri.TryCreate(uri,UriKind.Absolute,out var parsed)&&string.Equals(parsed.Scheme,"touchtoys",StringComparison.OrdinalIgnoreCase);
        if(args.Length==0)return (uri==null||validUri)&&(string.IsNullOrWhiteSpace(launchArguments)||validUri);
        if(args.Length==1)return (args[0]=="--settings"||IsStartup(args))&&uri==null||(validUri&&args[0]==uri);
        return args.Length==2&&args[0]=="--uri"&&validUri&&args[1]==uri;
    }
    internal static bool PlainInteractiveLaunch(string[] args,string? uri,string? launchArguments,bool startupActivation)=>
        !startupActivation&&args.Length==0&&uri==null&&string.IsNullOrWhiteSpace(launchArguments);
    internal static bool InitialSettingsRequested(bool startupActivation,bool explicitSettings,bool detachedSettings)=>
        !startupActivation&&(explicitSettings||detachedSettings);
    internal static bool ForwardSettingsToExisting(bool startupActivation,bool plainInteractive,bool explicitSettings)=>
        !startupActivation&&(plainInteractive||explicitSettings);
    internal static bool CanShowStartupAvailability(string[] args,string? startupUri,string? launchArguments,bool startupActivation) =>
        IsOrdinaryActivation(args,startupUri,launchArguments) &&
        ShouldOpenSettingsWhenCoreDormant(startupActivation,
            args.Length==1&&args[0]=="--settings"||startupUri=="touchtoys://native-settings",startupUri);
    internal static bool ShouldOpenSettingsWhenCoreDormant(bool startupActivation,bool settingsWake,string? startupUri){
        // Only explicitly requested Settings may appear without working input.
        // Ordinary cold launch and Windows StartupTask remain background-only.
        return !startupActivation&&settingsWake;
    }    internal const string DuplicateHandlesFlag="--native-duplicate-handles";
    private const uint ProcessDuplicateHandle=0x0040,ProcessQueryLimitedInformation=0x1000,Synchronize=0x00100000;
    private const uint DuplicateSameAccess=0x00000002;
    [DllImport("kernel32.dll",SetLastError=true)]private static extern nint OpenProcess(uint access,bool inherit,uint processId);
    [DllImport("kernel32.dll",SetLastError=true)]private static extern bool DuplicateHandle(nint sourceProcess,nint sourceHandle,nint targetProcess,out nint targetHandle,uint desiredAccess,bool inherit,uint options);
    [DllImport("kernel32.dll")]private static extern nint GetCurrentProcess();
    [DllImport("kernel32.dll",SetLastError=true)]private static extern bool CloseHandle(nint handle);
    [DllImport("kernel32.dll")]private static extern uint GetProcessId(nint handle);
    internal static bool TryParse(string[] args,out nint[] handles){
        var ok=TryParse(args,out handles,out var reservation);
        if(reservation!=0)CloseHandle(reservation);
        return ok;
    }
    internal static bool TryParse(string[] args,out nint[] handles,out nint reservation){
        handles=Array.Empty<nint>();reservation=0;
        if(args.Length==6&&args[0]==Flag){
            var result=new nint[5];var distinct=new HashSet<ulong>();
            ulong max=IntPtr.Size==8?ulong.MaxValue:uint.MaxValue;
            for(int i=0;i<5;i++){
                string text=args[i+1];if(text.Length==0)return false;
                foreach(char c in text)if(c<'0'||c>'9')return false;
                if(!ulong.TryParse(text,NumberStyles.None,CultureInfo.InvariantCulture,out ulong value)||value==0||value>=max||!distinct.Add(value))return false;
                result[i]=unchecked((nint)value);
            }
            handles=result;return true;
        }
        if(args.Length!=9||args[0]!=Flag||args[1]!=DuplicateHandlesFlag)return false;
        if(!uint.TryParse(args[2],NumberStyles.None,CultureInfo.InvariantCulture,out uint parentPid)||parentPid==0)return false;
        static bool ParseHandle(string text,bool optional,out nint value){
            value=0;if(optional&&text=="0")return true;
            if(!ulong.TryParse(text,NumberStyles.None,CultureInfo.InvariantCulture,out ulong raw)||raw==0||raw>long.MaxValue)return false;
            value=unchecked((nint)(long)raw);return true;
        }
        if(!ParseHandle(args[3],false,out var sourceStop)||!ParseHandle(args[4],false,out var sourceReady)||
            !ParseHandle(args[5],false,out var sourceClean)||!ParseHandle(args[6],false,out var sourceOwner)||
            !ParseHandle(args[7],true,out var sourceReservation)||!ParseHandle(args[8],true,out var sourceExit))return false;
        var sourceValues=new[]{sourceStop,sourceReady,sourceClean,sourceOwner,sourceReservation,sourceExit};
        var sourceDistinct=new HashSet<nint>();foreach(var value in sourceValues)if(value!=0&&!sourceDistinct.Add(value))return false;
        nint parent=OpenProcess(ProcessDuplicateHandle|ProcessQueryLimitedInformation|Synchronize,false,parentPid);
        if(parent==0)return false;
        var duplicated=new List<nint>();bool success=false;
        try{
            bool Copy(nint source,out nint target){
                target=0;if(source==0)return true;
                if(!DuplicateHandle(parent,source,GetCurrentProcess(),out target,0,true,DuplicateSameAccess)||target==0)return false;
                duplicated.Add(target);return true;
            }
            if(!Copy(sourceStop,out var stop)||!Copy(sourceReady,out var ready)||!Copy(sourceClean,out var clean)||
                !Copy(sourceOwner,out var owner)||!Copy(sourceReservation,out var lease)||!Copy(sourceExit,out var exitRequestHandle))return false;
            var targetDistinct=new HashSet<nint>();foreach(var value in new[]{stop,ready,clean,owner,lease,exitRequestHandle})if(value!=0&&!targetDistinct.Add(value))return false;
            if(GetProcessId(owner)!=parentPid)return false;
            handles=new[]{stop,ready,clean,owner,exitRequestHandle};reservation=lease;success=true;return true;
        }finally{
            CloseHandle(parent);
            if(!success){foreach(var handle in duplicated)CloseHandle(handle);handles=Array.Empty<nint>();reservation=0;}
        }
    }
}
