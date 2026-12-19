using TouchAssistant.Models;
using TouchAssistant.Core;
using System.Text.Json;
int n=0;void Check(bool x,string label){if(!x)throw new Exception(label);n++;}
var s=new Settings();s.Gamepad.Controls[0].X=123;s.Gamepad.Controls[1].Size=120;s.Normalize();Check(s.Gamepad.Layouts.Count==1&&s.Gamepad.Controls[1].Width==120,"Legacy layout and size migration");
s.Gamepad.AddLayout("游戏");s.Gamepad.Controls[0].X=456;s.Gamepad.Controls[0].Directions[0].Keys=new(){38};s.Gamepad.Controls[1].Style="Rounded";s.Gamepad.Controls[1].Width=160;s.Gamepad.Controls[1].Height=64;s.Gamepad.Controls[1].Icon="图";
s.Gamepad.SelectLayout(0);Check(s.Gamepad.Controls[0].X==123&&s.Gamepad.Controls[0].Directions[0].Keys[0]==87,"Layouts independent");s.Gamepad.SelectLayout(1);s.Normalize();
var restored=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(s))!;restored.Normalize();Check(restored.Gamepad.ActiveLayout==1&&restored.Gamepad.Controls[0].X==456,"Active layout persisted");restored.Gamepad.SelectLayout(0);Check(restored.Gamepad.Controls[0].X==123,"Inactive layout persisted");restored.Gamepad.SelectLayout(1);Check(restored.Gamepad.Controls[1].Width==160&&restored.Gamepad.Controls[1].Height==64&&restored.Gamepad.Controls[1].Icon=="图","Button appearance persisted");
restored.Gamepad.Controls[1].CornerRadius=double.NaN;restored.Normalize();Check(restored.Gamepad.Controls[1].CornerRadius==16,"Invalid radius normalized");
var events=new List<string>();using(var held=new GamepadKeys((keys,down)=>events.Add((down?"D":"U")+string.Join(",",keys)))){held.Set("first",new[]{87});held.Set("second",new[]{87,38});held.Clear();Check(events.Count==3&&events[^1].StartsWith("U"),"Suppression/layout switch releases all holds");}
s.Gamepad.Layouts[s.Gamepad.ActiveLayout].Shield=new(){Enabled=true,Width=1200,Height=300,X=20,Y=30};s.Gamepad.AddLayout("防误触副本");s.Gamepad.Layouts[^1].Shield.Width=800;s.Normalize();restored=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(s))!;restored.Normalize();Check(restored.Gamepad.Layouts[^1].Shield.Enabled&&restored.Gamepad.Layouts[^1].Shield.Width==800&&restored.Gamepad.Layouts[^2].Shield.Width==1200,"Independent shield layouts persist");Check(restored.Gamepad.Layouts[^1].Shield.X==20,"Shield position saved");
Console.WriteLine($"PASS {n} V0.8.19 targeted checks");
namespace TouchAssistant.Native {internal static class SystemInputControl {public static void RestoreSaved(string path)=>throw new InvalidOperationException();}}
