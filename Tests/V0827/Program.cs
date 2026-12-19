using TouchAssistant.Core;
using TouchAssistant.Models;
using System.Text.Json;
void Check(bool v,string m){if(!v)throw new Exception(m);}
foreach(var size in new[]{(180d,140d),(360d,260d),(900d,700d)}) foreach(string placement in new[]{"Top","Bottom","Left","Right"}) foreach(double middleWidth in new[]{20d,36d,64d,160d}) {
 var layout=new TouchpadLayout(size.Item1,size.Item2,placement,middleWidth);
 foreach(var pair in new[]{(layout.LeftButton,0x201),(layout.MiddleButton,0x203),(layout.RightButton,0x202)}){var r=pair.Item1;Check(layout.Hit(r.Left+r.Width/2,r.Top+r.Height/2)==pair.Item2,"button mapping");Check(!r.IntersectsWith(layout.Surface),"overlap");}
 var a=layout.Surface;Check(layout.Hit(a.Left+a.Width/2,a.Top+a.Height/2)==0,"surface hit");Check(layout.Hit(size.Item1/2,15)==0,"grip hit");
 Check(layout.LeftButton.Width*layout.LeftButton.Height+layout.RightButton.Width*layout.RightButton.Height+layout.MiddleButton.Width*layout.MiddleButton.Height+a.Width*a.Height==size.Item1*(size.Item2-30),"gaps");
 if(placement is "Left" or "Right")Check(layout.LeftButton.Bottom==layout.RightButton.Top,"not stacked");
}
foreach(bool top in new[]{false,true}){var old=new VirtualTouchpadSettings{ButtonsOnTop=top};Check(old.EffectiveButtonPlacement==(top?"Top":"Bottom"),"legacy migration");old.ButtonPlacement="Right";var copy=JsonSerializer.Deserialize<VirtualTouchpadSettings>(JsonSerializer.Serialize(old))!;Check(copy.EffectiveButtonPlacement=="Right","serialization");}

var settings=new Settings();settings.VirtualTouchpad.Enabled=true;settings.VirtualTouchpad.JoystickSize=96;settings.Normalize();Check(settings.MouseJoysticks.Pointer.Enabled&&settings.MouseJoysticks.Pointer.Size==96,"joystick migration");settings.VirtualTouchpad.Enabled=false;settings.Normalize();Check(settings.MouseJoysticks.Pointer.Enabled,"joystick still tied to pad");
settings.GestureApps.Add(new(){Target="editor.exe",Options=new(){HoldSeconds=.7,Bindings=new(){new(){Fingers=2,Gesture="Tap",Action=GestureAction.BuiltIn("Desktop")}}}});settings.BottomApps.Add(new(){Target="editor.exe",Bottom=GestureAction.BuiltIn("Desktop")});settings.Normalize();TouchAssistant.Native.Win32.Current=1;Check(TouchAssistant.Services.ApplicationBindings.Gestures(settings).HoldSeconds==.7,"app gesture selection");Check(ReferenceEquals(TouchAssistant.Services.ApplicationBindings.Bottom(settings),settings.EdgeGestures[2]),"edge incorrectly app bound");TouchAssistant.Native.Win32.Current=2;Check(ReferenceEquals(TouchAssistant.Services.ApplicationBindings.Gestures(settings),settings.MultiTouch),"gesture global fallback");
var clone=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(settings))!;clone.Normalize();Check(clone.GestureApps[0].Options.Bindings.Count==1,"gesture save");Check(clone.BottomApps.Count==1,"legacy configuration lost");
Console.WriteLine("PASS: 96-DIP side buttons, four layout boundaries; independent joystick migration; application gesture selection/global fallback; edges stay global; serialization.");
var cached=new JsonSerializerOptions{WriteIndented=true};_=JsonSerializer.Serialize(settings,cached);
object Measure(bool reuse){long start=GC.GetAllocatedBytesForCurrentThread();var watch=System.Diagnostics.Stopwatch.StartNew();for(int n=0;n<200;n++)_=JsonSerializer.Serialize(settings,reuse?cached:new JsonSerializerOptions{WriteIndented=true});return new{Milliseconds=watch.Elapsed.TotalMilliseconds,AllocatedBytes=GC.GetAllocatedBytesForCurrentThread()-start};}
var benchmark=new{Scenario="200 settings serializations on one thread; no disk/GUI; same normalized settings",PreviousNewOptions=Measure(false),ReusedOptions=Measure(true)};
Directory.CreateDirectory("artifacts");File.WriteAllText("artifacts/v0827-serialization.json",JsonSerializer.Serialize(benchmark,new JsonSerializerOptions{WriteIndented=true}));
namespace TouchAssistant.Native{internal static class SystemInputControl{public static void RestoreSaved(string p){}}internal static class Win32{public static nint Current=1;public static nint GetForegroundWindow()=>Current;public static uint GetWindowThreadProcessId(nint h,out uint pid){pid=12345;return 1;}}}
namespace TouchAssistant.Services{internal static class WindowCatalog{public static HashSet<string> TargetsForWindow(nint h)=>new(){h==1?"editor.exe":"other.exe"};public static bool MatchesTarget(string target,HashSet<string> values)=>values.Contains(target);}}
