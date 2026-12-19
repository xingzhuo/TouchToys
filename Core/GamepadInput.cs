using System;
using System.Collections.Generic;
using System.Linq;
namespace TouchAssistant.Core;
internal static class GamepadGeometry
{
    internal static double Reflow(double position,double oldOrigin,double oldLength,double newOrigin,double newLength,double extent)
    {
        if(oldLength<=0)return Math.Clamp(position,newOrigin,newOrigin+Math.Max(0,newLength-extent));
        double ratio=Math.Clamp((position-oldOrigin)/Math.Max(1,oldLength-extent),0,1);
        return newOrigin+ratio*Math.Max(0,newLength-extent);
    }
    public static int Direction(double x,double y,double radius)=>Math.Sqrt(x*x+y*y)<radius*.24?-1:((int)Math.Floor((Math.Atan2(y,x)*180/Math.PI+90+382.5)/45))%8;
}
internal sealed class GamepadKeys:IDisposable
{
    private readonly Dictionary<object,int[]> held=new();private readonly Action<IReadOnlyList<int>,bool> send;
    public GamepadKeys(Action<IReadOnlyList<int>,bool> send)=>this.send=send;
    public void Set(object control,IEnumerable<int> values)
    {
        var next=values.Distinct().ToArray();if(next.Any(k=>k<=0||(k>=256&&(k<0x201||k>0x205))))throw new InvalidOperationException("按键编号无效。");
        var prior=held.GetValueOrDefault(control)??Array.Empty<int>();var before=held.Values.SelectMany(x=>x).ToHashSet();if(next.Length==0)held.Remove(control);else held[control]=next;
        var after=held.Values.SelectMany(x=>x).ToHashSet();var up=before.Except(after).ToArray();var down=after.Except(before).ToArray();try{if(up.Length>0)send(up,false);if(down.Length>0)send(down,true);}catch{held[control]=prior.Concat(next).Distinct().ToArray();throw;}
    }
    public void Clear(){var all=held.Values.SelectMany(x=>x).Distinct().ToArray();if(all.Length>0)send(all,false);held.Clear();}
    public void Dispose()=>Clear();
}
