using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

namespace TouchAssistant.Core;

[StructLayout(LayoutKind.Sequential)]
internal readonly record struct PassiveTouchContact(uint Id,int X,int Y,uint Tip);

/// <summary>Tracks exactly one complete, validated HID device stream. Absence is not a release.</summary>
internal sealed class PassiveTouchFrames
{
    private readonly Dictionary<uint,PassiveTouchContact> active=new(GestureSettingsDefaults.MaxTouchContacts);
    private nuint owner;
    private long last;
    private bool waitingForLift;
    public bool Active=>active.Count!=0;
    public bool Idle=>owner==0;
    public long Last=>last;
    public void Reset(){active.Clear();owner=0;last=0;waitingForLift=false;}

    public void Break(nuint source,Action cancel)
    {
        if(owner!=source||owner==0)return;
        waitingForLift=true;
        active.Clear();
        cancel();
    }

    public void Feed(nuint source,ReadOnlySpan<PassiveTouchContact> frame,long now,
        Action<PassiveTouchContact,bool,bool> contact,Action cancel)
    {
        if(source==0||(owner!=0&&owner!=source))return;
        if(frame.Length==0){
            if(owner==source){Reset();cancel();}
            return;
        }
        if(frame.Length>GestureSettingsDefaults.MaxTouchContacts){Break(source,cancel);return;}
        bool hasTip=false;
        for(int i=0;i<frame.Length;i++){
            if(frame[i].Tip>1){Break(source,cancel);return;}
            hasTip|=frame[i].Tip!=0;
            for(int j=0;j<i;j++)if(frame[j].Id==frame[i].Id){Break(source,cancel);return;}
        }
        if(waitingForLift){if(!hasTip)Reset();return;}
        if(owner==0){
            if(!hasTip)return;
            owner=source;
        }
        if(active.Count!=0&&(now<last||now-last>750)){
            Break(source,cancel);if(!hasTip)Reset();return;
        }
        foreach(var previous in active.Keys){
            bool seen=false;
            foreach(var point in frame)if(point.Id==previous){seen=true;break;}
            if(!seen){Break(source,cancel);if(!hasTip)Reset();return;}
        }
        last=now;
        // Publish downs/moves before releases so mixed frames cannot split one gesture.
        foreach(var point in frame){
            if(point.Tip==0)continue;
            bool down=!active.ContainsKey(point.Id);
            active[point.Id]=point;
            contact(point,down,false);
        }
        foreach(var point in frame){
            if(point.Tip!=0||!active.Remove(point.Id,out var retained))continue;
            contact(retained,false,true);
        }
        if(active.Count==0)Reset();
    }
}
