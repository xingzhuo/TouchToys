using TouchAssistant.Models;
using System.Text.Json;
void Check(bool value,string message){if(!value)throw new Exception(message);}
var oldMouse=JsonSerializer.Deserialize<MouseJoystickOptions>("{\"Size\":96,\"X\":300,\"Y\":400}")!;
Check(oldMouse.ShakeToClose&&oldMouse.Size==96&&oldMouse.X==300&&oldMouse.Y==400,"mouse grip migration preserves position/size");
oldMouse.ShakeToClose=false;
Check(!JsonSerializer.Deserialize<MouseJoystickOptions>(JsonSerializer.Serialize(oldMouse))!.ShakeToClose,"mouse shake preference persistence");
foreach(var pair in new[]{("Volume","音量+","音量-"),("Scroll","向下滚动","向上滚动"),("Zoom","放大","缩小"),("Undo","重做","撤销")}){
 var tool=new DialTool{Preset=pair.Item1};Check(tool.RotationHint(1)==pair.Item2&&tool.RotationHint(-1)==pair.Item3,"direction hint");tool.Clockwise.Label="自定义";Check(tool.RotationHint(1)=="自定义"&&tool.RotationHint(-1)==pair.Item3,"custom hint lost");}
var customTool=new DialTool{Name="工具名",Preset="Custom"};Check(customTool.RotationHint(1,"Ctrl + C")=="Ctrl + C","custom binding fallback");customTool.Clockwise.Label="复制内容";Check(customTool.RotationHint(1,"Ctrl + C")=="复制内容","custom label precedence");
var settings=new Settings{ArkSize=92,ArkOpacity=.6,ArkX=123};settings.Normalize();Check(!settings.WheelMask&&!settings.WheelCancelOutside,"ring defaults");Check(settings.ArkProfiles[0].Options!.ArkSize==92,"legacy Ark migration");
settings.ArkProfiles.Add(new(){Target="editor.exe",Options=new(){ArkSize=120,ArkOpacity=.8}});settings.Normalize();TouchAssistant.Native.Win32.Current=1;Check(TouchAssistant.Services.ApplicationBindings.ArkOptions(settings).ArkSize==120,"app Ark selection");TouchAssistant.Native.Win32.Current=2;Check(TouchAssistant.Services.ApplicationBindings.ArkOptions(settings).ArkSize==92,"global fallback");
var control=new GamepadControl{Joystick=true};Check(control.CenterTap.Kind==ActionKind.None&&control.CenterDoubleTap.Kind==ActionKind.None,"center defaults");control.CenterTap=GestureAction.BuiltIn("Desktop");settings.Gamepad.Controls.Add(control);
var copy=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(settings))!;copy.Normalize();Check(copy.Gamepad.Controls.Last().CenterTap.Command=="Desktop","center persistence");Check(copy.ArkProfiles[1].Options!.ArkSize==120&&copy.ArkProfiles[0].Options!.ArkX==123,"Ark persistence");
Console.WriteLine("PASS: directional Dial hints/custom labels; Ark migration, app/global selection and persistence; ring defaults; joystick center defaults/persistence.");
namespace TouchAssistant.Native{internal static class SystemInputControl{public static void RestoreSaved(string p){}}internal static class Win32{public static nint Current=1;public static nint GetForegroundWindow()=>Current;public static uint GetWindowThreadProcessId(nint h,out uint pid){pid=12345;return 1;}}}
namespace TouchAssistant.Services{internal static class WindowCatalog{public static HashSet<string> TargetsForWindow(nint h)=>new(){h==1?"editor.exe":"other.exe"};public static bool MatchesTarget(string target,HashSet<string> values)=>values.Contains(target);}}
