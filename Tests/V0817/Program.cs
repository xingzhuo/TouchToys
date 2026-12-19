using TouchAssistant.Core;
using TouchAssistant.Models;
using System.Text.Json;
int count=0;
void Check(bool passed,string message){if(!passed)throw new Exception(message);count++;}
var taps=new IndicatorTaps();
Check(taps.Tap(0,0,0,500)==null,"Single tap deferred");
Check(taps.Flush(499)==null&&taps.Flush(500)=="Tap","Single tap dispatches after double-click interval");
taps.Tap(1000,0,0,500);Check(taps.Tap(1200,0,0,500)=="DoubleTap"&&taps.Flush(1600)==null,"Double tap never dispatches single");
taps.Tap(2000,0,0,500);Check(!taps.CanCombine(2100,100,0),"Distant taps are independent");taps.Reset();Check(taps.Flush(3000)==null,"Cancellation clears pending tap");
foreach(double dpi in new[]{1,1.5,2,3}){
 double height=1920,threshold=height/3/dpi;
 Check(!BottomGesture.StartMenuReached(threshold,height,dpi)&&BottomGesture.StartMenuReached(threshold+1,height,dpi),"One third threshold accounts for physical DPI");
 Check(BottomGesture.Release(80,4000,2080,height,dpi)==0,"Low blur collapses regardless of screen origin");
 Check(BottomGesture.Release(110,4000,2080,height,dpi)==1,"Short travel with sufficient blur keeps cards");
}
Check(InputSurfacePolicy.IsSharedRoot(0,"Windows.UI.Core.CoreWindow"),"Shared root rejected regardless of geometry");
Check(!InputSurfacePolicy.IsSharedRoot(42,"Windows.UI.Core.CoreWindow"),"Existing keyboard child path preserved");
var settings=new Settings();settings.Normalize();
Check(settings.IndicatorActions["Tap"].Command=="StartMenu"&&settings.IndicatorActions["DoubleTap"].Command=="Desktop","Indicator default taps");
Check(settings.IndicatorActions["Left"].Command=="NextApp"&&settings.IndicatorActions["Right"].Command=="PreviousApp"&&settings.IndicatorActions["Down"].Kind==ActionKind.None,"Swipe defaults");
settings.IndicatorActions["Tap"]=new(){Kind=ActionKind.Keys,Keys=new(){65},Enabled=false};settings.IndicatorActions.Remove("Down");
var restored=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(settings))!;restored.Normalize();
Check(!restored.IndicatorActions["Tap"].Enabled&&restored.IndicatorActions["Tap"].Keys[0]==65&&restored.IndicatorActions.ContainsKey("Down"),"Saved bindings preserved and missing binding migrated");
for(int i=0;i<=100;i++){var v=SummonCurve.CompactAt(i/100d,25d/29);Check(v.Outer>=.72-1e-10&&v.Outer<1.04&&Math.Abs(v.Inner/v.Outer-25d/29)<1e-10,"Compact dot rings remain proportional with bounded overshoot");}
Check(SummonCurve.CompactAt(1,.8)==(.8,1),"Exact final size");
Console.WriteLine($"PASS {count} incremental checks; native ARM64 input hardware not tested");
namespace TouchAssistant.Native {internal static class SystemInputControl {public static void RestoreSaved(string path){throw new InvalidOperationException("Native recovery must not run in pure tests");}}}
