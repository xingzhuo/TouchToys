using TouchAssistant.Models;
using TouchAssistant.Core;
using System.Text.Json;
int count=0;void Check(bool ok,string message){if(!ok)throw new Exception(message);count++;}
var s=new Settings{ArkFollow=false};s.ArkProfiles.Add(new(){Target="fixture.exe"});s.Normalize();Check(s.ArkProfiles.All(p=>p.Follow==false),"legacy follow migrated");s.ArkProfiles[1].Follow=true;s.ArkProfiles[1].AllPinned=true;s.Gamepad.ShowLayoutSelector=true;s.Gamepad.LayoutSelector.Width=217;s.Gamepad.LayoutSelector.X=92;
s.Normalize();Check(s.ArkProfiles[0].Follow==false&&s.ArkProfiles[1].Follow==true,"per-app follow stays independent");
var restored=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(s))!;restored.Normalize();Check(restored.ArkProfiles[1].AllPinned&&restored.Gamepad.ShowLayoutSelector&&restored.Gamepad.LayoutSelector.Width==217&&restored.Gamepad.LayoutSelector.X==92,"new options persist");
var events=new List<string>();using(var held=new GamepadKeys((keys,down)=>events.Add((down?"D":"U")+string.Join(",",keys)))){var a=new object();var b=new object();held.Set(a,new[]{0x201,87});held.Set(b,new[]{0x201});held.Set(a,Array.Empty<int>());Check(events[^1]=="U87","shared mouse button remains held");held.Set(b,Array.Empty<int>());Check(events[^1]=="U513","last owner releases mouse");held.Set(a,new[]{0x204});held.Clear();Check(events[^1]=="U516","wheel binding can clear without retaining owner");}
var copied=JsonSerializer.Deserialize<GamepadControl>(JsonSerializer.Serialize(s.Gamepad.Controls[0]))!;copied.Directions[0].Keys.Clear();Check(s.Gamepad.Controls[0].Directions[0].Keys.Count>0,"copied directional bindings independent");
Console.WriteLine($"PASS {count} V0.8.21 targeted checks");
namespace TouchAssistant.Native{internal static class SystemInputControl{public static void RestoreSaved(string path)=>throw new InvalidOperationException();}}
