using TouchAssistant.Core;
using TouchAssistant.Services;
var events=new List<PadEvent>();var pad=new TouchpadGesture(events.Add);
void Feed(uint message,uint id,double x,double y,long time)=>pad.Feed(message,id,x,y,time);
void Require(bool value,string message){if(!value)throw new Exception(message);}
// Pointer updates can arrive separately, even when both fingers move together.
Feed(0x246,1,100,100,0);Feed(0x246,2,160,100,10);
Feed(0x245,1,100,112,160);Feed(0x245,2,160,112,165);
Feed(0x245,1,100,150,180);Feed(0x245,2,160,150,185);
Require(events.Any(e=>e.Kind=="Wheel"&&e.Y<0),"Two fingers did not scroll down");
Feed(0x247,1,100,150,200);Feed(0x247,2,160,150,205);
Require(events.Count(e=>e.Kind=="Down")==events.Count(e=>e.Kind=="Up"),"Drag button left held after scrolling");
events.Clear();Feed(0x246,1,100,100,300);Feed(0x246,2,160,100,310);Feed(0x245,2,160,130,500);
Require(events.Any(e=>e.Kind=="Down")&&events.Any(e=>e.Kind=="Move")&&!events.Any(e=>e.Kind=="Wheel"),"Stationary-finger drag regressed");pad.Reset();
Require(events.Last().Kind=="Up","Cancel did not release drag");
events.Clear();Feed(0x246,1,100,100,600);Feed(0x246,2,160,100,610);Feed(0x247,1,100,100,650);Feed(0x247,2,160,100,660);
Require(events.Count==1&&events[0].Kind=="Click"&&events[0].Button==0x202,"Two-finger tap regressed");
foreach(var language in Localization.Codes.Skip(2)){Localization.Use(language);Require(Localization.T("基础设置")!="基础设置",language+" translation missing");Require(Localization.T("user custom label") == "user custom label","Custom text changed");}
Localization.Use("zh-CN");Require(Localization.T("基础设置")=="基础设置","Chinese fallback broken");
Console.WriteLine("PASS: staggered two-finger scrolling, release/cancel, anchor drag, two-finger right click, seven locale catalogs and fallback");

foreach(double ratio in new[]{0d,.25,.5,.75,1}){double x=ratio*(1920-180);double portrait=GamepadGeometry.Reflow(x,0,1920,0,1080,180);Require(Math.Abs(portrait/(1080-180)-ratio)<.0001,"Portrait relative position changed");double restored=GamepadGeometry.Reflow(portrait,0,1080,0,1920,180);Require(Math.Abs(restored-x)<.001,"Rotation round trip moved control");}
Require(GamepadGeometry.Reflow(1900,0,1920,0,1080,180)<=900,"Control outside portrait bounds");
Console.WriteLine("PASS: landscape/portrait relative positions, round trip and screen bounds");

var settings=new TouchAssistant.Models.Settings();settings.Gamepad.Controls.Add(new(){BackgroundColor="#123456",Opacity=.72,IdleOpacity=.24,WorkWidth=1920,WorkHeight=1080});settings.VirtualTouchpad.IdleOpacity=.31;settings.Language="de";settings.Normalize();
var json=System.Text.Json.JsonSerializer.Serialize(settings);var restoredSettings=System.Text.Json.JsonSerializer.Deserialize<TouchAssistant.Models.Settings>(json)!;restoredSettings.Normalize();var button=restoredSettings.Gamepad.Controls.Last();
Require(button.BackgroundColor=="#123456"&&button.Opacity==.72&&button.IdleOpacity==.24&&button.WorkWidth==1920&&restoredSettings.VirtualTouchpad.IdleOpacity==.31&&restoredSettings.Language=="de","New appearance or layout settings did not persist");
Console.WriteLine("PASS: color, normal/idle opacity, rotation reference and language persistence");
namespace TouchAssistant.Native{internal static class SystemInputControl{internal static void RestoreSaved(string path){}}}
namespace TouchAssistant.Services{internal static class Diagnostics{internal static void Error(Exception error,string context){}internal static void State(string tag,string details){}internal static void Event(string component,string message){}}}
