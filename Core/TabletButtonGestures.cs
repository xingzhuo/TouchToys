using System;
using System.Collections.Generic;
namespace TouchAssistant.Core;
// HID state recognition, independent of Windows volume suppression.
internal sealed class TabletButtonGestures
{
    readonly long[] downAt=new long[3],deadline=new long[3];
    readonly int[] clicks=new int[3];
    int previous,consumed,combos; bool initialized;
    // Only released buttons with pending click classification need a timed flush.
    public bool HasPendingFlush=>(clicks[0]>0&&(previous&1)==0)||(clicks[1]>0&&(previous&2)==0)||(clicks[2]>0&&(previous&4)==0);
    internal static bool NeedsTimer(bool connected,bool paused,bool pendingFlush,bool volumeLease,bool restoreAudio)
        =>volumeLease||(!paused&&connected&&(pendingFlush||restoreAudio));
    public void Reset(){previous=consumed=combos=0;initialized=false;Array.Clear(clicks);Array.Clear(deadline);}
    public List<int> Update(int mask,long now)
    {
        var result=Flush(now);mask&=7;
        // Do not trigger a release for buttons held before the reader connected.
        if(!initialized){initialized=true;previous=mask;consumed=mask;return result;}
        for(int i=0;i<3;i++)if((mask&(1<<i))!=0&&(previous&(1<<i))==0){downAt[i]=now;consumed&=~(1<<i);}
        int[] pairs={3,5,6};int overlap=0;
        for(int i=0;i<3;i++){
            int bits=pairs[i];if((mask&bits)!=bits)continue;
            // Power chords require power first, not volume first or a simultaneous initial report.
            bool ordered=i==2||((previous&1)!=0&&downAt[0]<downAt[i+1]);
            if(!ordered)continue;
            overlap|=1<<i;if((combos&(1<<i))!=0)continue;
            consumed|=bits;for(int b=0;b<3;b++)if((bits&(1<<b))!=0){clicks[b]=0;deadline[b]=0;}
            result.Add(12+i);
        }
        combos=overlap;
        for(int i=0;i<3;i++){
            int bit=1<<i;if((previous&bit)==0||(mask&bit)!=0)continue;
            if((consumed&bit)!=0){consumed&=~bit;continue;}
            long held=now-downAt[i];if(held>=5000){clicks[i]=0;continue;}
            if(held>=500){clicks[i]=0;result.Add(i*4+3);}
            else if(++clicks[i]==3){clicks[i]=0;result.Add(i*4+2);}
            else deadline[i]=now+350;
        }
        previous=mask;return result;
    }
    public List<int> Flush(long now){var result=new List<int>();for(int i=0;i<3;i++)if(clicks[i]>0&&(previous&(1<<i))==0&&now>=deadline[i]){result.Add(i*4+clicks[i]-1);clicks[i]=0;}return result;}
}
