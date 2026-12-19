using System;
using System.Collections.Generic;
using System.Linq;
using TouchAssistant.Models;
namespace TouchAssistant.Core;

// Uniform-size, translation invariant comparison. Direction and aspect ratio remain significant.
internal static class ShapeGesture
{
    public static double Length(IReadOnlyList<GesturePoint> path)=>Enumerable.Range(1,Math.Max(0,path.Count-1)).Sum(i=>Distance(path[i-1],path[i]));
    private static double Distance(GesturePoint a,GesturePoint b)=>Math.Sqrt(Math.Pow(a.X-b.X,2)+Math.Pow(a.Y-b.Y,2));
    public static List<GesturePoint> Normalize(IReadOnlyList<GesturePoint> path)
    {
        var result=new List<GesturePoint>();if(path.Count<2||path.Any(p=>!double.IsFinite(p.X)||!double.IsFinite(p.Y)))return result;
        double length=Length(path);if(length<1)return result;double target=0,walked=0;int segment=1;
        for(int i=0;i<64;i++){
            target=length*i/63;while(segment<path.Count-1&&walked+Distance(path[segment-1],path[segment])<target){walked+=Distance(path[segment-1],path[segment]);segment++;}
            var a=path[segment-1];var b=path[segment];double distance=Distance(a,b),t=distance>0?Math.Clamp((target-walked)/distance,0,1):0;result.Add(new(a.X+(b.X-a.X)*t,a.Y+(b.Y-a.Y)*t));
        }
        double minX=result.Min(p=>p.X),minY=result.Min(p=>p.Y),size=Math.Max(result.Max(p=>p.X)-minX,result.Max(p=>p.Y)-minY);if(size<1)return new();
        double cx=result.Average(p=>p.X),cy=result.Average(p=>p.Y);return result.Select(p=>new GesturePoint((p.X-cx)/size,(p.Y-cy)/size)).ToList();
    }
    public static MultiTouchBinding? Match(IReadOnlyList<GesturePoint> path,int fingers,IEnumerable<MultiTouchBinding> bindings,double strictness=60)
    {
        if(Length(path)<60)return null;var sample=Normalize(path);if(sample.Count!=64)return null;
        MultiTouchBinding? best=null;double first=double.MaxValue,second=double.MaxValue;
        foreach(var binding in bindings.Where(b=>b.Action.Enabled&&b.Fingers==fingers&&b.Gesture=="Custom"&&b.Paths.Count==0&&b.Points.Count>=2)){
            var template=Normalize(binding.Points);if(template.Count!=64)continue;double score=Math.Sqrt(sample.Select((p,i)=>Math.Pow(Distance(p,template[i]),2)).Average());
            if(score<first){second=first;first=score;best=binding;}else second=Math.Min(second,score);
        }
        return first<=.32-.24*Math.Clamp((strictness-30)/60,0,1)&&second-first>=.035?best:null;
    }
    public static MultiTouchBinding? MatchPaths(IReadOnlyList<List<GesturePoint>> paths,IEnumerable<MultiTouchBinding> bindings,double strictness=60)
    {
        if(paths.Count==0||paths.Count>5||!paths.Any(p=>Length(p)>=60))return null;
        double StrokeScore(IReadOnlyList<GesturePoint> a,IReadOnlyList<GesturePoint> b){bool ta=Length(a)<20,tb=Length(b)<20;if(ta!=tb)return 10;if(ta)return 0;var x=Normalize(a);var y=Normalize(b);if(x.Count!=64||y.Count!=64)return 10;return Math.Sqrt(x.Select((p,i)=>Math.Pow(Distance(p,y[i]),2)).Average());}
        MultiTouchBinding? best=null;double first=double.MaxValue,second=double.MaxValue;
        foreach(var binding in bindings.Where(b=>b.Action.Enabled&&b.Gesture=="Custom"&&b.Fingers==paths.Count&&b.Paths.Count==paths.Count)){
            double score=10;var used=new bool[paths.Count];
            void Assign(int i,double worst){if(worst>=score)return;if(i==paths.Count){score=worst;return;}for(int j=0;j<paths.Count;j++){if(used[j])continue;used[j]=true;Assign(i+1,Math.Max(worst,StrokeScore(paths[i],binding.Paths[j])));used[j]=false;}}
            Assign(0,0);if(score<first){second=first;first=score;best=binding;}else second=Math.Min(second,score);
        }
        return first<=.35-.24*Math.Clamp((strictness-30)/60,0,1)&&second-first>=.035?best:null;
    }

}

internal sealed class ShapeSequence
{
    private readonly Dictionary<uint,GesturePoint> points=new();
    private readonly ShapeRecording recording=new();
    private readonly List<GesturePoint> path=new();
    private long started;private int peak;private bool invalid,releasing;
    public GesturePoint EndCenter {get;private set;}=new();
    public void Reset(){points.Clear();path.Clear();recording.Reset();peak=0;invalid=releasing=false;}
    public MultiTouchBinding? Feed(uint id,double x,double y,bool down,bool up,bool cancel,long now,MultiTouchSettings options)
    {
        if(down)recording.Down(id,x,y,now,0,options.MaxSpacing);else recording.Move(id,x,y);
        if(up||cancel)recording.Up(id);
        if(down){if(points.Count==0&&peak==0)started=now;if(releasing||now-started>220||points.ContainsKey(id)||points.Values.Any(p=>Math.Sqrt(Math.Pow(x-p.X,2)+Math.Pow(y-p.Y,2))>options.MaxSpacing))invalid=true;points[id]=new(x,y);if(points.Count>peak){peak=points.Count;path.Clear();}if(peak>5)invalid=true;}
        if(cancel)invalid=true;
        if(points.ContainsKey(id))points[id]=new(x,y);
        if(!releasing&&points.Count==peak&&points.Count>0){var p=new GesturePoint(points.Values.Average(p=>p.X),points.Values.Average(p=>p.Y));if(path.Count==0||Math.Abs(p.X-path[^1].X)+Math.Abs(p.Y-path[^1].Y)>=2)path.Add(p);if(path.Count>512){for(int i=path.Count-2;i>0;i-=2)path.RemoveAt(i);}}
        if(up||cancel){points.Remove(id);releasing=true;}
        if(points.Count!=0||peak==0)return null;
        if(recording.Paths.Count>0)EndCenter=new(recording.Paths.Values.Average(p=>p[^1].X),recording.Paths.Values.Average(p=>p[^1].Y));
        var result=!invalid&&now-started<=10000?(ShapeGesture.MatchPaths(recording.Paths.Values.ToList(),options.Bindings,options.MatchStrictness)??ShapeGesture.Match(path,peak,options.Bindings,options.MatchStrictness)):null;Reset();return result;
    }
}
