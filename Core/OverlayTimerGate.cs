using System;
namespace TouchAssistant.Core;

// Owner-thread admission for a single existing UI timer. A queued Tick is
// not proof that the current arm has reached its deadline.
internal struct OverlayTimerGate
{
    private long due;
    internal bool Running{get;private set;}
    internal bool Closed{get;private set;}
    internal long Generation{get;private set;}
    internal bool Start(long now,long delay,bool repeating){
        if(Closed||(Running&&repeating))return false;
        Generation++;due=now+Math.Max(1,delay);Running=true;return true;
    }
    internal bool Enter(long now,bool repeating,out long remaining){
        remaining=0;if(!Running||Closed)return false;
        if(now<due){remaining=due-now;return false;}
        if(!repeating)Running=false;
        return true;
    }
    internal void Stop(){Generation++;Running=false;}
    internal void Close(){Closed=true;Stop();}
}
