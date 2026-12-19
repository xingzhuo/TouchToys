using System.Text.Json;
using System.Text.Json.Nodes;
using TouchAssistant.Models;
using TouchAssistant.Native;
using TouchAssistant.Services;

int checks=0;
void Check(bool ok,string description)
{
    if(!ok)throw new Exception(description);
    checks++;
}
var s=JsonSerializer.Deserialize("""
    {"BallColor":"#123456","BallSize":64,"BallApps":[{"Name":"Legacy","Target":"legacy.exe","Gestures":[]}]}
    """,SettingsJsonContext.Default.Settings)!;
s.Normalize();
var legacy=s.BallApps[0];
Check(legacy.Appearance is null && legacy.Gestures.Count==13,"legacy binding remains valid and inherits the global appearance");
Check(s.AppearanceForBall(legacy).Color=="#123456" && s.AppearanceForBall(legacy).Size==64,"legacy appearance had used the global values");
var oldJson=JsonSerializer.SerializeToNode(s,SettingsJsonContext.Default.Settings)!;
Check(!oldJson["BallApps"]![0]!.AsObject().ContainsKey("Appearance"),"legacy profile has no optional appearance member in JSON");
var editor=new BallAppProfile{Target="editor.exe",Appearance=s.AppearanceForBall(legacy)};
var reader=new BallAppProfile{Target="reader.exe",Appearance=s.AppearanceForBall(null)};
s.BallApps.Add(editor);
s.BallApps.Add(reader);
s.SetBallAppearance(editor,s.AppearanceForBall(editor) with {
    Color="#aa5500",Size=78,Opacity=.67,IdleSeconds=1,IdleOpacity=.12,HoldSeconds=.4,MouseEnabled=false,MoveOutline=false,ShakeToClose=false
});
Check(s.AppearanceForBall(null).Color=="#123456" && s.BallSize==64 && s.Opacity==1 && s.MouseEnabled,"application edit must not alter any shared appearance field");
Check(s.AppearanceForBall(reader).Color=="#123456" && s.AppearanceForBall(reader).Size==64,"unrelated app appearance untouched");
s.SetBallAppearance(null,s.AppearanceForBall(null) with {Color="#336699",Size=52});
Check(s.AppearanceForBall(legacy).Color=="#336699" && s.AppearanceForBall(legacy).Size==52,"unedited legacy scope still follows globals");
Check(s.AppearanceForBall(editor).Color=="#AA5500" && s.AppearanceForBall(reader).Color=="#123456","independent scopes insulated from global edits");
var before=JsonSerializer.SerializeToUtf8Bytes(s,SettingsJsonContext.Default.Settings);
s.SetBallAppearance(editor,s.AppearanceForBall(editor) with {Opacity=.54});
var bytes=JsonSerializer.SerializeToUtf8Bytes(s,SettingsJsonContext.Default.Settings);
Check(SettingsChangeDetection.Compare(before,bytes)==SettingsChangeScope.Ball,"editing an existing profile emits the scoped Ball update");
var restored=JsonSerializer.Deserialize(bytes,SettingsJsonContext.Default.Settings)!;
restored.Normalize();
Check(restored.AppearanceForBall(restored.BallApps[1])==s.AppearanceForBall(editor),"all scoped appearance fields survive persistence");
Check(restored.BallApps[0].Appearance is null && restored.BallApps[1].Gestures.Count==13,"round trip keeps legacy state and gesture actions");
Win32.Current=1;
Check(ApplicationBindings.BallProfile(restored)==restored.BallApps[1],"foreground resolves matching editor");
Win32.Current=3;
Check(restored.AppearanceForBall(ApplicationBindings.BallProfile(restored)).Color=="#AA5500","opening settings preserves the prior foreground app profile");
Win32.Current=2;
Check(restored.AppearanceForBall(ApplicationBindings.BallProfile(restored)).Color=="#123456","switching foreground applies the other app's own color");
Win32.Current=4;
Check(ApplicationBindings.BallProfile(restored) is null && restored.AppearanceForBall(null).Color=="#336699","unbound app fallback");
Check(!JsonSerializer.SerializeToNode(new Settings(),SettingsJsonContext.Default.Settings)!["BallApps"]!.AsArray().Any(),"fresh settings still serialize an empty profile collection");
Console.WriteLine($"PASS: {checks} ball profile appearance/migration/foreground checks");

namespace TouchAssistant.Native
{
    internal static class Win32
    {
        internal static nint Current=1;
        public static nint GetForegroundWindow()=>Current;
        public static uint GetWindowThreadProcessId(nint h,out uint pid){pid=h==3?(uint)Environment.ProcessId:314159;return 1;}
    }
    internal static class SystemInputControl{public static void RestoreSaved(string path){}}
}
namespace TouchAssistant.Services
{
    internal static class WindowCatalog
    {
        public static HashSet<string> TargetsForWindow(nint h)=>new(){h==1?"editor.exe":h==2?"reader.exe":"other.exe"};
        public static bool MatchesTarget(string match,HashSet<string> values)=>values.Contains(match);
    }
}
