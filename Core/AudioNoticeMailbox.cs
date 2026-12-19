using System;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace TouchAssistant.Core;

// Fixed prefix of AUDIO_VOLUME_NOTIFICATION_DATA. Channel data is not needed;
// the system owns the callback buffer and it must never escape the callback.
[StructLayout(LayoutKind.Sequential)]
internal readonly struct AudioNotificationHeader(Guid context,int muted,float scalar)
{
    internal readonly Guid Context=context;
    internal readonly int Muted=muted;
    internal readonly float Scalar=scalar;
    internal static unsafe bool TryDecode(nint pointer,out AudioNotificationHeader value){
        value=pointer==0?default:Unsafe.ReadUnaligned<AudioNotificationHeader>((void*)pointer);
        return pointer!=0&&float.IsFinite(value.Scalar)&&value.Scalar>=0&&value.Scalar<=1;
    }
}

internal readonly record struct AudioNotice(float Scalar,bool Muted,long WriteVersion,bool Valid)
{
    internal double EffectiveLevel=>Muted?0d:Scalar*100d; internal bool CanUse(long version)=>Valid&&WriteVersion==version&&(version&1)==0;
}

// One copied notification, not a queue. Locks protect only value state, never
// COM calls, dispatch, unsubscribe or continuations.
internal sealed class AudioNoticeMailbox
{
    internal static readonly Guid LocalWriteContext=new("d79ea65e-2c47-48cb-8a8e-41bc0cebd768");
    private readonly object gate=new();
    private long binding,revision;
    private bool enabled,closed;
    private AudioNotice? pending;
    internal long Binding{get{lock(gate)return binding;}}
    internal long BeginBinding(){
        lock(gate){if(closed)return 0;enabled=true;pending=null;revision++;return ++binding;}
    }
    internal void Invalidate(){
        lock(gate){enabled=false;pending=null;revision++;binding++;}
    }
    internal void Invalidate(long generation){
        lock(gate){if(binding==generation){enabled=false;pending=null;revision++;binding++;}}
    }
    internal bool Publish(long generation,AudioNotice notice){
        lock(gate){
            if(closed||!enabled||binding!=generation)return false;
            pending=notice;revision++;return true;
        }
    }
    internal bool TryTake(out AudioNotice notice,out long stamp){
        lock(gate){stamp=revision;notice=pending.GetValueOrDefault();bool present=pending.HasValue;pending=null;return present;}
    }
    internal long DiscardAndStamp(){lock(gate){pending=null;return revision;}}
    internal bool Current(long stamp){lock(gate)return !closed&&stamp==revision;}
    internal void Close(){lock(gate){closed=true;enabled=false;pending=null;revision++;binding++;}}
}
