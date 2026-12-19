using TouchAssistant.Models;
using TouchAssistant.Core;
var events=new List<PadEvent>();var pad=new TouchpadGesture(events.Add);int checks=0;void Check(bool ok,string name){if(!ok)throw new Exception(name);checks++;}
void Down(uint id,double x,double y)=>pad.Feed(0x246,id,x,y,0);void Move(uint id,double x,double y)=>pad.Feed(0x245,id,x,y,80);void Up(uint id,double x,double y)=>pad.Feed(0x247,id,x,y,120);
Down(1,0,0);Up(1,0,0);Check(events.Single().Button==0x201,"single tap");events.Clear();
Down(1,0,0);Down(2,100,0);Up(1,0,0);Up(2,100,0);Check(events.Single().Button==0x202,"two finger right click");events.Clear();
Down(1,0,0);Down(2,100,0);Move(2,115,15);Check(events.Any(e=>e.Kind=="Down"&&e.Button==0x201)&&events.Any(e=>e.Kind=="Move"),"anchored left drag");Up(1,0,0);Up(2,115,15);Check(events.Count(e=>e.Kind=="Up")==1&&!events.Any(e=>e.Kind=="Click"),"drag release without right click");events.Clear();
Down(1,0,0);Down(2,100,0);Down(3,50,0);Move(3,50,20);Check(events.Any(e=>e.Kind=="Wheel"&&e.Y<0)&&!events.Any(e=>e.Kind=="Down"),"third finger scroll");Up(1,0,0);Up(2,100,0);Up(3,50,20);Check(!events.Any(e=>e.Kind=="Click"),"scroll does not click");events.Clear();
Down(1,0,0);Down(2,100,0);Down(3,50,0);Up(1,0,0);Up(2,100,0);Up(3,50,0);Check(events.Single().Button==0x203,"middle click");events.Clear();Down(1,0,0);Down(2,100,0);Move(2,120,0);pad.Reset();Check(events.Last().Kind=="Up","cancel releases drag");
var drag=new TwoFingerDrag();int starts=0,ends=0,total=0;void Begin()=>starts++;void End()=>ends++;void Shift(int x,int y)=>total+=x;
Check(!drag.Feed(0x246,1,0,0,Begin,Shift,End),"first touch preserved");Check(drag.Feed(0x246,2,100,0,Begin,Shift,End)&&starts==1,"two touch takeover");drag.Feed(0x245,1,20,0,Begin,Shift,End);drag.Feed(0x245,2,120,0,Begin,Shift,End);Check(total==20,"centroid movement");drag.Feed(0x247,1,20,0,Begin,Shift,End);Check(drag.Feed(0x247,2,120,0,Begin,Shift,End)&&ends==1,"trailing touch consumed");
var settings=new Settings();settings.Gamepad.Controls[1].Text="旧文字";settings.Gamepad.Controls[1].Icon="★";settings.Normalize();Check(settings.Gamepad.Controls[1].Appearance!.Label=="旧文字"&&settings.Gamepad.Controls[1].Appearance!.Icon=="★","appearance migration");settings.Gamepad.Controls[1].Appearance!.Label="新文字";settings.Normalize();Check(settings.Gamepad.Controls[1].Appearance!.Label=="新文字","appearance migration idempotent");settings.VirtualTouchpad.Opacity=0;settings.Normalize();Check(settings.VirtualTouchpad.Opacity==.1,"touchpad remains locatable");
Console.WriteLine($"PASS {checks} V0.8.22 targeted checks");
namespace TouchAssistant.Native{internal static class SystemInputControl{public static void RestoreSaved(string path)=>throw new InvalidOperationException();}}
