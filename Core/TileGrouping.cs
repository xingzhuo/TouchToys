using System;
using System.Collections.Generic;
using System.Linq;
namespace TouchAssistant.Core;

internal readonly record struct TileRect(double X,double Y,double Width,double Height)
{
    public double Right=>X+Width;
    public double Bottom=>Y+Height;
    public double Area=>Math.Max(0,Width)*Math.Max(0,Height);
    public double Overlap(TileRect other)=>Math.Max(0,Math.Min(Right,other.Right)-Math.Max(X,other.X))*Math.Max(0,Math.Min(Bottom,other.Bottom)-Math.Max(Y,other.Y));
}
internal static class TileGrouping
{
    // Geometry-based grouping: do not assume undocumented Windows Snap identifiers.
    public static List<int> Find(IReadOnlyList<TileRect> windows,TileRect work,double tolerance)
    {
        var eligible=Enumerable.Range(0,windows.Count).Where(i=>{var r=windows[i];return r.Area>=work.Area*.15&&r.Area<=work.Area*.85&&r.X>=work.X-tolerance&&r.Y>=work.Y-tolerance&&r.Right<=work.Right+tolerance&&r.Bottom<=work.Bottom+tolerance;}).Take(12).ToArray();
        foreach(int first in eligible){var group=new List<int>{first};foreach(int i in eligible){if(i==first||group.Any(j=>windows[i].Overlap(windows[j])>Math.Min(windows[i].Area,windows[j].Area)*.015))continue;group.Add(i);
                if(group.Count<2)continue;double sum=group.Sum(j=>windows[j].Area);double left=group.Min(j=>windows[j].X),top=group.Min(j=>windows[j].Y),right=group.Max(j=>windows[j].Right),bottom=group.Max(j=>windows[j].Bottom);
                if(sum>=work.Area*.90&&sum<=work.Area*1.02&&Math.Abs(left-work.X)<=tolerance&&Math.Abs(top-work.Y)<=tolerance&&Math.Abs(right-work.Right)<=tolerance&&Math.Abs(bottom-work.Bottom)<=tolerance)return group;
            }}return new();
    }
}
