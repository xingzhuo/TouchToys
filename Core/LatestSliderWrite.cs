using System;

namespace TouchAssistant.Core;

// Owner-dispatcher-only. A real write owns the lane until its await completes.
// Intermediate input replaces one pending value, not an operation queue.
internal struct LatestSliderWrite
{
    private int? pending,inFlight;
    private long nextDue;
    private bool flush,inFlightCurrent;
    internal bool Busy=>inFlight.HasValue;
    internal bool Pending=>pending.HasValue;
    internal void Queue(int level){
        pending=inFlightCurrent&&inFlight==level?null:level;
        if(!pending.HasValue)flush=false;
    }
    internal void Flush(){if(pending.HasValue)flush=true;}
    internal bool TryBegin(long now,int interval,out int level,out long delay){
        level=0;delay=0;
        if(Busy||!pending.HasValue)return false;
        if(!flush&&now<nextDue){delay=nextDue-now;return false;}
        level=pending.Value;pending=null;inFlight=level;inFlightCurrent=true;flush=false;
        nextDue=now+Math.Max(1,interval);
        return true;
    }
    internal void Complete(){inFlight=null;inFlightCurrent=false;}
    internal void CancelPending(){pending=null;flush=false;nextDue=0;inFlightCurrent=false;}
}
