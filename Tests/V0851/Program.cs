using TouchAssistant.Core;
using TouchAssistant.Models;
using System.Text.Json;
int checks=0;
void Check(bool ok,string message){if(!ok)throw new Exception(message);checks++;}
foreach(var (width,height) in new[]{(180d,140d),(360d,260d),(900d,700d)})foreach(string placement in new[]{"Top","Bottom","Left","Right"}){
    var layout=new TouchpadLayout(width,height,placement);
    var zones=new[]{layout.LeftButton,layout.MiddleButton,layout.RightButton,layout.Surface};
    for(int i=0;i<zones.Length;i++)for(int j=i+1;j<zones.Length;j++)Check(!zones[i].IntersectsWith(zones[j]),"Overlapping touch zones");
    Check(Math.Abs(zones.Sum(r=>r.Width*r.Height)-width*(height-30))<.01,"Touch zones leave a gap");
    Check(layout.Hit(layout.MiddleButton.Left+2,layout.MiddleButton.Top+2)==0x203,"Middle hit target");
    if(placement is "Top" or "Bottom")Check(layout.MiddleButton.Width<layout.LeftButton.Width&&layout.LeftButton.Right==layout.MiddleButton.Left&&layout.MiddleButton.Right==layout.RightButton.Left,"Middle key is not between left and right");
    else Check(layout.MiddleButton.Left==layout.LeftButton.Right&&layout.MiddleButton.Height==layout.LeftButton.Height+layout.RightButton.Height,"Side middle key alignment");
}
var output=new List<(string Kind,double Delta)>();var enabled=new HashSet<string>{"Tap"};
var middle=new TouchpadMiddleGesture(enabled.Contains,(k,d)=>output.Add((k,d)),()=>500);
middle.Down(0,0,0);middle.Up(0,0,100);Check(output.Count==1&&output[0].Kind=="Tap","Middle tap");
output.Clear();middle.Down(0,0,1000);middle.Move(0,-20);middle.Up(0,-40,1200);middle.Tick(2000);Check(output.Count==2&&output.All(e=>e.Kind=="Up"),"Scrolling leaked a click");
output.Clear();enabled.Add("DoubleTap");middle.Down(0,0,3000);middle.Up(0,0,3050);Check(output.Count==0,"Single fired before double");middle.Down(0,0,3100);middle.Up(0,0,3150);Check(output.Single().Kind=="DoubleTap","Double arbitration");
output.Clear();enabled.Add("TripleTap");for(int i=0;i<3;i++){middle.Down(0,0,4000+i*100);middle.Up(0,0,4050+i*100);}Check(output.Single().Kind=="TripleTap","Triple arbitration");
output.Clear();middle.Down(0,0,5000);middle.Up(0,0,5050);middle.Tick(5500);Check(output.Single().Kind=="Tap","Pending single timeout");
output.Clear();enabled.Add("Hold");middle.Down(0,0,6000);middle.Tick(6501);middle.Tick(6600);middle.Up(0,0,6700);Check(output.Single().Kind=="Hold","Hold must fire once without a tap");
output.Clear();middle.Down(0,0,7000);middle.Up(0,0,7050);middle.Reset();middle.Tick(8000);Check(output.Count==0&&!middle.NeedsTick,"Cancel left pending middle action");
var events=new List<PadEvent>();var matches=new List<(int Fingers,string Kind)>();var bindings=new HashSet<(int,string)>{(2,"PinchOut"),(2,"PinchIn"),(3,"Up"),(3,"Down"),(3,"Left"),(3,"Right"),(4,"Up"),(4,"Down"),(4,"Left"),(4,"Right")};
var pad=new TouchpadGesture(events.Add,(f,k)=>bindings.Contains((f,k)),(f,k)=>matches.Add((f,k)));
void Feed(uint msg,uint id,double x,double y,long time)=>pad.Feed(msg,id,x,y,time);
Feed(0x246,1,0,0,0);Feed(0x246,2,100,0,5);Feed(0x247,1,0,0,60);Feed(0x247,2,100,0,65);Check(events.Single().Button==0x202,"Default two-finger right click");
events.Clear();Feed(0x246,1,0,0,1000);Feed(0x246,2,100,0,1005);Feed(0x245,1,-12,0,1050);Feed(0x245,2,112,0,1055);Feed(0x247,1,-12,0,1100);Feed(0x247,2,112,0,1105);Check(matches.Count>0&&matches.All(m=>m.Kind=="PinchOut")&&!events.Any(e=>e.Kind is "Wheel" or "Click"),"Pinch out leaked scroll or click");
matches.Clear();events.Clear();Feed(0x246,1,0,0,2000);Feed(0x246,2,100,0,2005);Feed(0x245,1,12,0,2050);Feed(0x245,2,88,0,2055);Feed(0x247,1,12,0,2100);Feed(0x247,2,88,0,2105);Check(matches.Count>0&&matches.All(m=>m.Kind=="PinchIn"),"Pinch in");
matches.Clear();events.Clear();Feed(0x246,1,0,0,3000);Feed(0x246,2,100,0,3005);Feed(0x245,1,0,14,3050);Feed(0x245,2,100,14,3055);Feed(0x245,1,0,30,3070);Feed(0x245,2,100,30,3075);pad.Reset();Check(matches.Count==0&&events.Any(e=>e.Kind=="Wheel"),"Parallel scroll misrecognized as pinch");
foreach(int fingers in new[]{3,4})foreach(var (direction,dx,dy) in new[]{("Up",0d,-70d),("Down",0d,70d),("Left",-70d,0d),("Right",70d,0d)}){
    matches.Clear();events.Clear();for(uint id=1;id<=fingers;id++)Feed(0x246,id,id*30,100,4000+id);
    for(uint id=1;id<=fingers;id++)Feed(0x245,id,id*30+dx,100+dy,4100+id);
    for(uint id=1;id<=fingers;id++)Feed(0x247,id,id*30+dx,100+dy,4200+id);
    Check(matches.Count==1&&matches[0]==(fingers,direction)&&events.Count==0,$"{fingers}-finger {direction} failed or leaked mouse input");
}
bindings.Add((2,"DoubleTap"));matches.Clear();events.Clear();for(int n=0;n<2;n++){Feed(0x246,1,0,0,5000+n*150);Feed(0x246,2,100,0,5005+n*150);Feed(0x247,1,0,0,5050+n*150);Feed(0x247,2,100,0,5055+n*150);}Check(matches.Single()==(2,"DoubleTap")&&events.Count==0,"Multi-finger double tap leaked right click");
var settings=JsonSerializer.Deserialize<Settings>("{\"VirtualTouchpad\":{\"ButtonsOnTop\":true}}")!;settings.Normalize();Check(settings.VirtualTouchpad.EffectiveButtonPlacement=="Top"&&settings.VirtualTouchpad.MiddleActions["Tap"].Keys.Single()==0x203,"Legacy defaults");
settings.VirtualTouchpad.MiddleActions["Hold"]=GestureAction.BuiltIn("Overview");settings.VirtualTouchpad.Gestures.Add(new(){Fingers=4,Gesture="Up",Action=GestureAction.BuiltIn("TaskView")});
var restored=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(settings))!;restored.Normalize();Check(restored.VirtualTouchpad.MiddleActions["Hold"].Command=="Overview"&&restored.VirtualTouchpad.Gestures.Any(b=>b.Fingers==4&&b.Gesture=="Up")&&restored.VirtualTouchpad.Gestures.Count(b=>b.Gesture=="PinchOut")==1,"Settings round trip / duplicate zoom defaults");
Console.WriteLine($"PASS: {checks} layout, middle interaction, pinch/scroll arbitration, two-finger tap, three/four-finger swipes, cancellation and persistence checks.");
namespace TouchAssistant.Native{internal static class SystemInputControl{internal static void RestoreSaved(string path){}}}
namespace TouchAssistant.Services{internal static class Diagnostics{internal static void Error(Exception error,string context){}internal static void State(string tag,string details){}}}
