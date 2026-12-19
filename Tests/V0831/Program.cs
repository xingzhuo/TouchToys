using TouchAssistant.Core;
using TouchAssistant.Models;
using TouchAssistant.Services;
void Require(bool b,string m){if(!b)throw new Exception(m);}
var motion=new ScrollMomentum();motion.Reset(0,0);motion.Sample(20,16);motion.Sample(50,32);motion.Release(40);Require(motion.Running,"No inertia");double total=0,previous=double.MaxValue;for(int t=56;t<4000;t+=16){double delta=motion.Step(t);Require(delta>=0&&delta<=previous+.001,"Inertia did not decelerate");previous=delta;total+=delta;}Require(total>20&&!motion.Running,"Inertia failed to stop");
motion.Reset(0,0);motion.Sample(-30,20);motion.Release(30);Require(motion.Step(46)<0,"Reverse direction failed");motion.Stop();Require(motion.Step(60)==0,"Touch interruption failed");motion.Reset(0,0);motion.Sample(30,20);motion.Release(500);Require(!motion.Running,"Paused gesture flung");
var s=new Settings();s.Gamepad.Controls.Add(new(){OutlineColor="#789ABC"});s.Normalize();var json=System.Text.Json.JsonSerializer.Serialize(s);var copy=System.Text.Json.JsonSerializer.Deserialize<Settings>(json)!;copy.Normalize();Require(copy.Gamepad.Controls.Last().OutlineColor=="#789ABC","Outline color not saved");copy.Gamepad.Controls.Last().OutlineColor="invalid";copy.Normalize();Require(copy.Gamepad.Controls.Last().OutlineColor=="#FFFFFF","Invalid outline fallback failed");
foreach(var lang in Localization.Codes.Skip(2)){Localization.Use(lang);foreach(var key in new[]{"描边颜色","侧边任务列表","选择二维码图片","闲置透明度"})Require(Localization.T(key)!=key,"Missing translation: "+lang+" "+key);}Require(Localization.T("My custom title")=="My custom title","Custom title translated");
Console.WriteLine("PASS: momentum deceleration, reverse, interruption, stale release; outline persistence and fallback; new locale keys");
namespace TouchAssistant.Native{internal static class SystemInputControl{internal static void RestoreSaved(string path){}}}
namespace TouchAssistant.Services{internal static class Diagnostics{internal static void Error(Exception error,string context){}internal static void State(string tag,string details){}internal static void Event(string component,string message){}}}
