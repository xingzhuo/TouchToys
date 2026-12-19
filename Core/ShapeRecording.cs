using System;
using System.Collections.Generic;
using System.Linq;
using TouchAssistant.Models;
namespace TouchAssistant.Core;

internal sealed class ShapeRecording
{
    private readonly Dictionary<uint,GesturePoint> contacts=new();
    public Dictionary<uint,List<GesturePoint>> Paths {get;}=new();
    public List<GesturePoint> Path {get;}=new();
    public int Active=>contacts.Count;
    public bool Contains(uint id)=>contacts.ContainsKey(id);
    public bool Complete {get;private set;}
    private bool invalid,releasing;private long started;private int peak,target;
    public void Reset(){contacts.Clear();Path.Clear();Paths.Clear();Complete=invalid=releasing=false;peak=0;}
    public void Down(uint id,double x,double y,long now,int fingers,double spacing)
    {
        if(contacts.Count==0){Reset();started=now;target=fingers;}
        if(releasing||now-started>220||contacts.ContainsKey(id)||contacts.Values.Any(p=>Math.Sqrt(Math.Pow(x-p.X,2)+Math.Pow(y-p.Y,2))>spacing))invalid=true;
        contacts[id]=new(x,y);Paths[id]=new(){new(x,y)};peak=Math.Max(peak,contacts.Count);if(target>0&&peak>target)invalid=true;
        Path.Clear();Sample();
    }
    public void Move(uint id,double x,double y){if(!contacts.ContainsKey(id))return;contacts[id]=new(x,y);var stroke=Paths[id];if(Math.Abs(stroke[^1].X-x)+Math.Abs(stroke[^1].Y-y)>=2)stroke.Add(new(x,y));if(stroke.Count>512)for(int i=stroke.Count-2;i>0;i-=2)stroke.RemoveAt(i);Sample();}
    private void Sample()
    {
        if(invalid||releasing||contacts.Count!=(target==0?peak:target))return;
        var point=new GesturePoint(contacts.Values.Average(p=>p.X),contacts.Values.Average(p=>p.Y));
        if(Path.Count==0||Math.Abs(Path[^1].X-point.X)+Math.Abs(Path[^1].Y-point.Y)>=2)Path.Add(point);
        if(Path.Count>512)for(int i=Path.Count-2;i>0;i-=2)Path.RemoveAt(i);
    }
    public void Up(uint id){if(!contacts.Remove(id))return;releasing=true;if(contacts.Count==0)Complete=!invalid&&(target==0||peak==target)&&Paths.Values.Any(p=>ShapeGesture.Length(p)>=60);}
}
