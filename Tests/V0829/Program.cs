using TouchAssistant.Models;
using TouchAssistant.Services;
using System.Text.Json;
void Check(bool value,string message){if(!value)throw new Exception(message);}
var settings=new Settings();settings.Normalize();
settings.ArkProfiles.Add(new(){Target="editor.exe",Options=new(){ArkSize=120}});
settings.DialApps.Add(new(){Target="editor.exe",Options=new(){Size=220}});
settings.GestureApps.Add(new(){Target="editor.exe",Options=new(){HoldSeconds=.7}});
settings.Gamepad.Layouts.Add(new(){Name="Editor",Target="editor.exe"});
Check(ReferenceEquals(ApplicationBindings.Dial(settings),settings.DialApps[0].Options),"Dial profile is always available");
Check(ReferenceEquals(ApplicationBindings.Gestures(settings),settings.GestureApps[0].Options),"Gesture profile is always available");
Check(ReferenceEquals(ApplicationBindings.Ark(settings),settings.ArkProfiles[1]),"Ark profile is always available");
Check(ReferenceEquals(ApplicationBindings.Layout(settings.Gamepad),settings.Gamepad.Layouts[1]),"Gamepad layout is always available");
Check(ApplicationBindings.Matches("editor.exe"),"Application target match");
Check(!ApplicationBindings.Matches("other.exe"),"Unmatched application remains on global settings");
Check(settings.ArkProfiles.Count==2&&settings.DialApps.Count==1&&settings.GestureApps.Count==1,"Feature access change deleted configuration");
settings.Gamepad.AutoSwitchEnglish=false;settings.Gamepad.SlideInput=false;
var copy=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(settings))!;copy.Normalize();
Check(!copy.Gamepad.AutoSwitchEnglish&&!copy.Gamepad.SlideInput,"Input preferences not persisted");
Console.WriteLine("PASS: all application-specific profiles are always free; configurations preserved; input switches persisted.");
namespace TouchAssistant.Services{internal static class WindowCatalog{public static HashSet<string> TargetsForWindow(nint h)=>new(){"editor.exe"};public static bool MatchesTarget(string target,HashSet<string> values)=>values.Contains(target);}}
namespace TouchAssistant.Native{internal static class SystemInputControl{public static void RestoreSaved(string p){}}internal static class Win32{public static nint GetForegroundWindow()=>1;public static uint GetWindowThreadProcessId(nint h,out uint pid){pid=12345;return 1;}}}
