using System;
namespace TouchAssistant.Core;

// Own only a bit this lease actually added; never restore a full style snapshot.
internal sealed class TemporaryStyleBit(long mask)
{
    internal bool Owned{get;private set;}
    internal bool Apply(Func<long?> read,Func<long,bool> write)
    {
        if(read() is not long current)return false;
        if((current&mask)!=0)return true;
        if(!write(current|mask))return false;
        Owned=true;
        return read() is long applied&&(applied&mask)!=0;
    }
    internal bool Restore(Func<long?> read,Func<long,bool> write)
    {
        if(!Owned)return true;
        if(read() is not long current)return false;
        if((current&mask)==0){Owned=false;return true;}
        if(!write(current&~mask)||read() is not long restored||(restored&mask)!=0)return false;
        Owned=false;return true;
    }
}
