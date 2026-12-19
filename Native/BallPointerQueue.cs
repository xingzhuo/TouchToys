using System.Collections.Generic;
namespace TouchAssistant.Native;

// UI-thread-only queue. Never drop Down/Up/Cancel; only replace an unsent
// adjacent Move. A transition overflow must close the presentation.
internal sealed class BallPointerQueue {
    internal readonly record struct Sample(uint Phase,int X,int Y,int Slot=-1);
    private readonly List<Sample> pending=new(8);
    private int contacts,owner=-2;
    internal int Count=>pending.Count;
    internal bool Enqueue(uint phase,int x,int y,int slot=-1){
        if(slot is <-1 or >=128||(phase!=1&&slot!=owner)||(slot>=0&&phase>=5))return false;
        if(phase is <1 or >7||x is <-1000000 or >1000000||y is <-1000000 or >1000000)return false;
        if(phase switch{1=>contacts!=0,2 or 3 or 5=>contacts!=1,4=>contacts==0,6 or 7=>contacts!=2,_=>true})return false;
        if((phase is 2 or 6)&&pending.Count>0&&pending[^1].Phase==phase){
            pending[^1]=new(phase,x,y,slot);return true;
        }
        if(phase==4&&pending.Count>0&&(pending[^1].Phase is 2 or 6))pending.RemoveAt(pending.Count-1);
        if(pending.Count>=8)return false;
        pending.Add(new(phase,x,y,slot));
        if(phase==1){contacts=1;owner=slot;}
        else if(phase==5)contacts=2;
        else if(phase is 3 or 4 or 7){contacts=0;owner=-2;}
        return true;
    }
    internal bool TryTake(out Sample sample){
        if(pending.Count==0){sample=default;return false;}
        sample=pending[0];pending.RemoveAt(0);return true;
    }
    internal void Clear(){pending.Clear();contacts=0;owner=-2;}
}