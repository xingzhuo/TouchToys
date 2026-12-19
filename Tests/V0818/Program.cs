using TouchAssistant.Core;
using TouchAssistant.Models;
using System.Text.Json;
int count=0;void Check(bool v,string message){if(!v)throw new Exception(message);count++;}
foreach(double scale in new[]{1,1.5,2,3})foreach(double height in new[]{960d,1920d,2880d}){
 Check(!BottomGesture.StartMenuReached(449,height,scale)&&BottomGesture.StartMenuReached(450,height,scale),"Fixed 450 DIP threshold independent of screen and scale");
 Check(BottomGesture.Release(80,height,0,height,scale)==0&&BottomGesture.Release(110,height,0,height,scale)==1,"Existing blur release threshold preserved");
}
MultiTouchRecognizer.Match? Swipe(double strictness){var r=new MultiTouchRecognizer();r.Feed(1,0,0,true,false,false,0,800,200,strictness);r.Feed(2,30,0,true,false,false,10,800,200,strictness);r.Feed(1,80,65,false,false,false,100,800,200,strictness);r.Feed(2,110,65,false,false,false,110,800,200,strictness);r.Feed(1,80,65,false,true,false,120,800,200,strictness);return r.Feed(2,110,65,false,true,false,130,800,200,strictness);}
Check(Swipe(30)?.Gesture=="Right"&&Swipe(90)==null,"Loose direction accepted, strict rejected");
var line=new List<GesturePoint>{new(0,0),new(100,0)};var curved=new List<GesturePoint>{new(0,0),new(50,40),new(100,0)};
var binding=new MultiTouchBinding{Gesture="Custom",Fingers=2,Points=line};
Check(ShapeGesture.Match(curved,2,new[]{binding},30)==binding&&ShapeGesture.Match(curved,2,new[]{binding},90)==null,"Shape tolerance changes with slider");
binding.Paths=new(){line,line};Check(ShapeGesture.MatchPaths(new[]{curved,line},new[]{binding},30)==binding&&ShapeGesture.MatchPaths(new[]{curved,line},new[]{binding},90)==null,"Multi-finger shape uses same strictness");
Check(Math.Abs(DialMotion.VolumeDelta(15,.05)-.1)<1e-9&&DialMotion.WheelDelta(15,.05)==-6,"Fine volume and scroll increments");
Check(Math.Abs(Enumerable.Repeat(.25,60).Sum(x=>DialMotion.VolumeDelta(x,1))-DialMotion.VolumeDelta(15,1))<1e-9,"Continuous rotation preserves cumulative amount");
Check(DialMotion.VolumeDelta(-15,1)==-2&&DialMotion.WheelDelta(-15,1)==120,"Both directions retain polarity");
var settings=new Settings();settings.Dial.Sensitivity=double.NaN;settings.MultiTouch.MatchStrictness=999;settings.Normalize();Check(settings.Dial.Sensitivity==1&&settings.MultiTouch.MatchStrictness==90,"Settings bounds and invalid values normalized");
settings.Dial.Sensitivity=.05;settings.Dial.RotationSound=true;settings.WheelMask=false;settings.WheelMaskClock=false;settings.MultiTouch.MatchStrictness=30;
var saved=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(settings))!;saved.Normalize();Check(saved.Dial.Sensitivity==.05&&saved.Dial.RotationSound&&!saved.WheelMask&&!saved.WheelMaskClock&&saved.MultiTouch.MatchStrictness==30,"New preferences persist");
for(int i=0;i<8;i++){double angle=(i*45-90)*Math.PI/180;Check(GamepadGeometry.Direction(Math.Cos(angle)*80,Math.Sin(angle)*80,100)==i,"Eight joystick directions");}
Check(GamepadGeometry.Direction(0,0,100)==-1,"Joystick deadzone releases keys");
var events=new List<string>();using(var held=new GamepadKeys((keys,down)=>events.Add((down?"D":"U")+string.Join(",",keys)))){
 held.Set("stick",new[]{87});held.Set("stick",new[]{87,68});held.Set("button",new[]{87});held.Set("stick",Array.Empty<int>());
 Check(string.Join(";",events)=="D87;D68;U68","Overlapping bindings retain held keys");held.Clear();Check(events[^1]=="U87","All keys released on cancellation");}
settings.Gamepad.Enabled=true;settings.Gamepad.Controls[0].X=123;settings.Gamepad.Controls[0].Y=234;var layout=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(settings))!;layout.Normalize();Check(layout.Gamepad.Controls[0].X==123&&layout.Gamepad.Controls[0].Directions.Count==8,"Joystick layout and eight bindings survive save");
settings.Gamepad.Controls.Add(new(){Joystick=true,Name="�ڶ�ҡ��",Size=220,X=456,Y=567,Directions=Enumerable.Range(0,8).Select(i=>new GestureAction{Kind=ActionKind.Keys,Keys=new(){65+i}}).ToList()});
layout=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(settings))!;layout.Normalize();
Check(layout.Gamepad.Controls.Count(c=>c.Joystick)==2&&layout.Gamepad.Controls[^1].X==456&&layout.Gamepad.Controls[^1].Size==220&&layout.Gamepad.Controls[^1].Directions[0].Keys[0]==65,"Multiple independent joysticks persist");
events.Clear();using(var held=new GamepadKeys((keys,down)=>events.Add((down?"D":"U")+string.Join(",",keys)))){held.Set("left",new[]{87});held.Set("right",new[]{38});held.Set("left",Array.Empty<int>());Check(string.Join(";",events)=="D87;D38;U87","Releasing one joystick leaves the other held");held.Clear();Check(events[^1]=="U38","Second joystick releases independently");}
Console.WriteLine($"PASS {count} V0.8.18 targeted checks");
namespace TouchAssistant.Native {internal static class SystemInputControl {public static void RestoreSaved(string path)=>throw new InvalidOperationException("Native recovery excluded from pure tests");}}
