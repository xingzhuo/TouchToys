using System;
namespace TouchAssistant.Core;

// Defer only when a higher tap count is bound. No single-tap side effect precedes a double/triple.
internal sealed class TapSequence
{
    private MultiTouchRecognizer.Match? pending;
    private int count, maximum;
    internal const int WindowMilliseconds=400;
    private long deadline;
    internal long? PendingDeadline=>pending.HasValue?deadline:null;
    public void Reset(){pending=null;count=0;}
    public MultiTouchRecognizer.Match? Displaced(MultiTouchRecognizer.Match match,long now)
    {
        if(pending is {} old&&(now>deadline||old.Fingers!=match.Fingers||Math.Sqrt(Math.Pow(old.X-match.X,2)+Math.Pow(old.Y-match.Y,2))>48))return Flush(deadline);
        return null;
    }
    public MultiTouchRecognizer.Match? Flush(long now)
    {
        if(pending is not {} match||now<deadline)return null;
        string kind=count switch{3=>"TripleTap",2=>"DoubleTap",_=>"Tap"};Reset();return match with{Gesture=kind};
    }
    public MultiTouchRecognizer.Match? Feed(MultiTouchRecognizer.Match match,long now,int maxTaps)
    {
        if(match.Gesture!="Tap"){Reset();return match;}
        if(pending is not {} previous||now>deadline||previous.Fingers!=match.Fingers||Math.Sqrt(Math.Pow(previous.X-match.X,2)+Math.Pow(previous.Y-match.Y,2))>48)count=0;
        pending=match;maximum=maxTaps;count++;deadline=now+WindowMilliseconds;
        return count>=maximum?Flush(deadline):null;
    }
}
