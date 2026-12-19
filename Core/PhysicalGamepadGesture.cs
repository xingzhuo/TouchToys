using System;
using System.Collections.Generic;

namespace TouchAssistant.Core;

// Held combinations fire once and re-arm only when their own chord is released.
internal static class PhysicalGamepadGesture
{
    public static bool Matches(uint required,uint current)=>required!=0&&(current&required)==required;
    public static bool Pressed(uint required,uint previous,uint current)=>Matches(required,current)&&!Matches(required,previous);
    public static uint Buttons(ushort buttons,byte leftTrigger,byte rightTrigger)=>
        (uint)buttons|(leftTrigger>=30?0x10000u:0)|(rightTrigger>=30?0x20000u:0);
}

// Membership is exact, ordered and reference-based. Each admitted slot checks
// the live list; entries are never mutated in place, so a synchronous action
// which edits settings cannot invalidate the snapshot already being traversed.
// Chord masks remain live (not cached) for the same reason.
internal sealed class GamepadBindingSnapshot<T> where T:class
{
    private readonly Func<T,bool> included;
    private readonly Func<T,uint> mask;
    private T[] entries=Array.Empty<T>();
    internal GamepadBindingSnapshot(Func<T,bool> included,Func<T,uint> mask){this.included=included;this.mask=mask;}
    internal T[] Capture(List<T> source)
    {
        int count=0;bool same=true;
        foreach(var item in source){
            if(!included(item))continue;
            if(count>=entries.Length||!ReferenceEquals(entries[count],item))same=false;
            count++;
        }
        if(same&&count==entries.Length)return entries;
        if(count==0)return entries=Array.Empty<T>();
        var next=new T[count];int index=0;
        foreach(var item in source)if(included(item)){
            if(index>=next.Length)throw new InvalidOperationException("Controller binding membership changed during capture.");
            next[index++]=item;
        }
        if(index!=next.Length)throw new InvalidOperationException("Controller binding membership changed during capture.");
        return entries=next;
    }
    internal (bool Prefix,bool SupersetDown) Chord(T[] snapshot,T binding,uint current)
    {
        uint required=mask(binding);bool prefix=false;
        foreach(var other in snapshot){
            if(ReferenceEquals(other,binding))continue;
            uint candidate=mask(other);
            if(candidate==required||(candidate&required)!=required)continue;
            prefix=true;
            if(PhysicalGamepadGesture.Matches(candidate,current))return (true,true);
        }
        return (prefix,false);
    }
    internal void Clear()=>entries=Array.Empty<T>();
}

// One state per binding and controller. Reset after focus/security/context changes.
internal sealed class GamepadTriggerState
{
    bool down, fired; long started, lastRelease=-10000;
    internal bool IsDown=>down;
    internal long? NextDeadline(string trigger,int holdMilliseconds)=>down&&!fired&&trigger=="LongPress"?started+holdMilliseconds:null;
    public bool Feed(bool pressed,string trigger,long now,int holdMilliseconds=600)
    {
        if(pressed&&!down){down=true;fired=false;started=now;if(trigger=="Press")return true;if(trigger=="DoubleClick"&&now-lastRelease<=350){lastRelease=-10000;fired=true;return true;}}
        if(pressed&&trigger=="LongPress"&&!fired&&now-started>=holdMilliseconds){fired=true;return true;}
        if(!pressed&&down){down=false;if(trigger=="DoubleClick"&&!fired&&now-started<600)lastRelease=now;else lastRelease=-10000;}
        return false;
    }
}
internal sealed class GamepadNavigationState
{
    int direction=-1;long next;uint held;long repeatAt;
    internal long? NextDeadline()=>direction>=0&&held!=0?System.Math.Min(next,repeatAt):direction>=0?next:held!=0?repeatAt:null;
    public static int Direction(uint buttons,short x,short y)
    {
        int dx=((buttons&8)!=0?1:0)-((buttons&4)!=0?1:0),dy=((buttons&2)!=0?1:0)-((buttons&1)!=0?1:0);
        if(dx!=0||dy!=0)return GestureGeometry.Direction(dx,dy);
        return (double)x*x+(double)y*y<12000d*12000?-1:GestureGeometry.Direction(x,-y);
    }
    public bool Move(int value,long now){if(value<0){direction=-1;return false;}if(value!=direction){direction=value;next=now+350;return true;}if(now<next)return false;next=now+130;return true;}
    public uint RepeatTriggers(uint buttons,long now){buttons&=0x30000;if(buttons==0){held=0;return 0;}if(buttons!=held){held=buttons;repeatAt=now+350;return buttons;}if(now<repeatAt)return 0;repeatAt=now+100;return buttons;}
}

// The center uses the same inter-click window as the touch dot, but never
// shares the touch timer or carries an unfinished sequence into another menu.
internal sealed class GamepadCenterTaps
{
    internal const int Single=8,Double=9,Triple=10,Hold=12;
    private int count;
    internal bool IsHeld{get;private set;}
    internal long? Deadline{get;private set;}
    internal static bool MapsToCenter(bool handoffFromXbox,int direction,int selected,uint pressed)=>
        handoffFromXbox&&direction<0&&selected<0&&(pressed&0x1000)!=0&&(pressed&0x2000)==0;
    internal void Reset(){count=0;IsHeld=false;Deadline=null;}
    internal int TakeDue(long now){
        if(Deadline is not long due||now<due)return 0;
        int result=IsHeld?Hold:7+count;Reset();return result;
    }
    internal int Press(long now,int holdMilliseconds){
        if(IsHeld)return 0;
        int due=TakeDue(now);
        if(due!=0)return due;
        IsHeld=true;Deadline=now+Math.Max(1,holdMilliseconds);
        return 0;
    }
    internal int Release(long now,int clickMilliseconds){
        if(!IsHeld)return 0;
        int due=TakeDue(now);
        if(due!=0)return due;
        IsHeld=false;
        if(++count==3){Reset();return Triple;}
        Deadline=now+Math.Max(1,clickMilliseconds);
        return 0;
    }
}

// Selection is committed only by the chosen confirm gesture; closing resets it immediately.
internal sealed class GamepadMenuSelection
{
    int selected=-1;
    public void Reset()=>selected=-1;
    public int Feed(int direction,uint pressed,bool confirmWithA){
        if((pressed&0x2000)!=0){Reset();return -2;}
        if(direction>=0)selected=direction;
        if((pressed&0x1000)!=0||direction<0&&!confirmWithA){int result=selected;Reset();return result;}
        return -1;
    }
}
