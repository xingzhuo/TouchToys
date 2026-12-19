using TouchAssistant.Core;
using TouchAssistant.Models;
using System.Text.Json;
void Check(bool v,string m){if(!v)throw new Exception(m);}
foreach(var size in new[]{(180d,140d),(360d,260d),(900d,700d)}) foreach(string placement in new[]{"Top","Bottom","Left","Right"}) {
 var layout=new TouchpadLayout(size.Item1,size.Item2,placement);
 foreach(var pair in new[]{(layout.LeftButton,0x201),(layout.MiddleButton,0x203),(layout.RightButton,0x202)}){var r=pair.Item1;Check(layout.Hit(r.Left+r.Width/2,r.Top+r.Height/2)==pair.Item2,"button mapping");Check(!r.IntersectsWith(layout.Surface),"overlap");}
 var a=layout.Surface;Check(layout.Hit(a.Left+a.Width/2,a.Top+a.Height/2)==0,"surface hit");Check(layout.Hit(size.Item1/2,15)==0,"grip hit");
 Check(layout.LeftButton.Width*layout.LeftButton.Height+layout.RightButton.Width*layout.RightButton.Height+layout.MiddleButton.Width*layout.MiddleButton.Height+a.Width*a.Height==size.Item1*(size.Item2-30),"gaps");
 if(placement is "Left" or "Right")Check(layout.LeftButton.Bottom==layout.RightButton.Top,"not stacked");
}
foreach(bool top in new[]{false,true}){var old=new VirtualTouchpadSettings{ButtonsOnTop=top};Check(old.EffectiveButtonPlacement==(top?"Top":"Bottom"),"legacy migration");old.ButtonPlacement="Right";var copy=JsonSerializer.Deserialize<VirtualTouchpadSettings>(JsonSerializer.Serialize(old))!;Check(copy.EffectiveButtonPlacement=="Right","serialization");}
Console.WriteLine("PASS: four placements at minimum/default/maximum sizes; hit mapping, surface/grip exclusion, no overlaps/gaps; legacy settings and serialization.");
namespace TouchAssistant.Native{internal static class SystemInputControl{public static void RestoreSaved(string p){}}}
