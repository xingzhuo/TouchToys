using System;
using System.Collections.Generic;
using System.Linq;
namespace TouchAssistant.Core;
internal readonly record struct PadEvent(string Kind,double X=0,double Y=0,int Button=0);
internal sealed class TouchpadGesture
{
    private sealed class Contact(double x,double y){public double StartX=x,StartY=y,X=x,Y=y;public double Travel=>Math.Sqrt(Math.Pow(X-StartX,2)+Math.Pow(Y-StartY,2));}
    private readonly Dictionary<uint,Contact> contacts=new();private readonly Action<PadEvent> emit;
    private readonly Func<int,string,bool> bound;
    private readonly Action<int,string> custom;
    private readonly Dictionary<uint,Contact> sequence=new();
    private bool customHeld,customInvalid,pinching;private double pinchDistance;
    private int pendingTaps,pendingFingers;private long tapDeadline;
    public bool NeedsTick=>contacts.Count>0||pendingTaps>0;
    private int maximum;private bool moved,dragging,ending;private long began;private uint scrolling;private bool twoScroll;private long pairBegan;
    public TouchpadGesture(Action<PadEvent> emit,Func<int,string,bool>? bound=null,Action<int,string>? custom=null){this.emit=emit;this.bound=bound??((_,_)=>false);this.custom=custom??((_,_)=>{});}
    private bool HasSwipes(int count)=>bound(count,"Up")||bound(count,"Down")||bound(count,"Left")||bound(count,"Right");
    public void Tick(long now,double holdMilliseconds=500){
        if(contacts.Count>0&&!moved&&!customHeld&&!customInvalid&&now-began>=holdMilliseconds&&bound(maximum,"Hold")){customHeld=true;pendingTaps=0;ReleaseDrag();custom(maximum,"Hold");}
        if(contacts.Count==0&&pendingTaps>0&&now>=tapDeadline)FlushTaps();
    }
    private void FlushTaps(){int fingers=pendingFingers,count=pendingTaps;pendingTaps=0;string kind=count>=3?"TripleTap":count==2?"DoubleTap":"Tap";if(bound(fingers,kind))custom(fingers,kind);else if(count==1&&fingers<=3)emit(new("Click",Button:fingers==3?0x203:fingers==2?0x202:0x201));}
    private void Tap(int fingers,long now){if(pendingTaps>0&&(pendingFingers!=fingers||now>tapDeadline))FlushTaps();pendingFingers=fingers;pendingTaps++;tapDeadline=now+350;int maximumTaps=bound(fingers,"TripleTap")?3:bound(fingers,"DoubleTap")?2:1;if(pendingTaps>=maximumTaps)FlushTaps();}
    public void Feed(uint message,uint id,double x,double y,long now)
    {
        if(message==0x246){Tick(now);if(contacts.Count==0){maximum=0;moved=ending=customHeld=customInvalid=false;sequence.Clear();began=now;}else if(now-began>220||sequence.ContainsKey(id))customInvalid=true;contacts[id]=new(x,y);sequence[id]=contacts[id];maximum=Math.Max(maximum,contacts.Count);if(contacts.Count==2){pairBegan=now;var pair=contacts.Values.ToArray();pinchDistance=Math.Sqrt(Math.Pow(pair[0].X-pair[1].X,2)+Math.Pow(pair[0].Y-pair[1].Y,2));}if(contacts.Count>=3){ReleaseDrag();scrolling=id;pairBegan=now;}return;}
        if(!contacts.TryGetValue(id,out var point))return;double dx=x-point.X,dy=y-point.Y;point.X=x;point.Y=y;
        if(point.Travel>6)moved=true;
        if(message==0x245&&!ending&&!customHeld){
            if(maximum==2&&contacts.Count==2&&(bound(2,"PinchIn")||bound(2,"PinchOut"))){
                var pair=contacts.Values.ToArray();double ax=pair[0].X-pair[0].StartX,ay=pair[0].Y-pair[0].StartY,bx=pair[1].X-pair[1].StartX,by=pair[1].Y-pair[1].StartY;
                double distance=Math.Sqrt(Math.Pow(pair[0].X-pair[1].X,2)+Math.Pow(pair[0].Y-pair[1].Y,2));
                double original=Math.Sqrt(Math.Pow(pair[0].StartX-pair[1].StartX,2)+Math.Pow(pair[0].StartY-pair[1].StartY,2));
                double centroid=Math.Sqrt(Math.Pow((ax+bx)/2,2)+Math.Pow((ay+by)/2,2));
                if(!pinching&&Math.Abs(distance-original)>12&&pair.All(p=>p.Travel>4)&&ax*bx+ay*by<0&&Math.Abs(distance-original)>centroid*1.3){pinching=true;twoScroll=false;ReleaseDrag();}
                if(pinching){double delta=distance-pinchDistance;int steps=(int)(delta/12);if(steps!=0){pinchDistance+=steps*12;string kind=steps>0?"PinchOut":"PinchIn";if(bound(2,kind))for(int i=0;i<Math.Abs(steps);i++)custom(2,kind);}return;}
            }
            if(!customInvalid&&HasSwipes(maximum)){ReleaseDrag();return;}
            if(maximum==1)emit(new("Move",dx,dy));
            else if(maximum==2&&contacts.Count==2){var other=contacts.First(p=>p.Key!=id).Value;if(point.Travel>6&&other.Travel>6){double ax=point.X-point.StartX,ay=point.Y-point.StartY,bx=other.X-other.StartX,by=other.Y-other.StartY;if(ax*bx+ay*by>0){ReleaseDrag();twoScroll=true;}}if(twoScroll){emit(new("Wheel",X:dx*1.5,Y:-dy*1.5));}else if(point.Travel>6&&other.Travel<8&&now-pairBegan>=130){if(!dragging){dragging=true;emit(new("Down",Button:0x201));}emit(new("Move",dx,dy));}}
            else if(maximum==3&&contacts.Count==3&&id==scrolling){var anchors=contacts.Where(p=>p.Key!=id).Select(p=>p.Value).ToArray();if(now-pairBegan>=130&&point.Travel>6&&anchors.All(p=>p.Travel<8)&&point.StartX>=anchors.Min(p=>p.StartX)-24&&point.StartX<=anchors.Max(p=>p.StartX)+24){emit(new("Wheel",Y:-dy*3));}}
        }
        if(message==0x247){
            if(dragging)ReleaseDrag();
            contacts.Remove(id);
            if(contacts.Count==0){
                int count=maximum;bool tap=!moved&&!customHeld&&now-began<=600;
                string? kind=null;
                if(!pinching&&!customHeld&&!customInvalid&&moved&&now-began<=1800&&sequence.Count==maximum){
                    double ax=sequence.Values.Average(p=>p.X-p.StartX),ay=sequence.Values.Average(p=>p.Y-p.StartY);bool horizontal=Math.Abs(ax)>Math.Abs(ay);double major=horizontal?ax:ay,minor=horizontal?ay:ax;
                    if(Math.Abs(major)>=40&&Math.Abs(major)>1.4*Math.Abs(minor)&&sequence.Values.All(p=>(horizontal?p.X-p.StartX:p.Y-p.StartY)*Math.Sign(major)>=24))kind=horizontal?(major>0?"Right":"Left"):(major>0?"Down":"Up");
                }
                ResetContacts();if(tap)Tap(count,now);else {pendingTaps=0;if(kind!=null&&bound(count,kind))custom(count,kind);}return;
            }
            // Keep the gesture alive while the anchor finger is still down. A new
            // second finger can start another drag pass without lifting the anchor.
            // The old code set ending=true and ignored every later move.
            ending=false;twoScroll=false;scrolling=0;
        }
    }
    private void ReleaseDrag(){if(dragging){dragging=false;emit(new("Up",Button:0x201));}}
    private void ResetContacts(){ReleaseDrag();contacts.Clear();sequence.Clear();maximum=0;ending=customHeld=customInvalid=moved=twoScroll=pinching=false;}
    public void Reset(){ResetContacts();pendingTaps=0;}
}
