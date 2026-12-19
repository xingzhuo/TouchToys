using System;
namespace TouchAssistant.Native;

// Window-local contact aggregation only. Gesture interpretation belongs to C++.
internal interface IPresentationTouchContacts {
    void Down(uint id,int x,int y,bool hit);
    void Move(uint id,int x,int y);
    void Up(uint id,int x,int y);
    void Lost(uint id);
    void Cancel();
    void CancelAll();
    void Reset();
}
internal sealed class PresentationTouchContacts : IPresentationTouchContacts {
    private readonly Action<uint,int,int> forward;
    private readonly Action abort;
    private uint first,second;
    private int firstX,firstY,secondX,secondY;
    private bool cancelled;
    internal PresentationTouchContacts(Action<uint,int,int> forward,Action abort){this.forward=forward;this.abort=abort;}
    internal bool Idle=>first==0&&second==0;
    internal bool Known(uint id)=>id!=0&&(id==first||id==second);
    private void Midpoint(uint phase)=>forward(phase,(int)(((long)firstX+secondX)/2),(int)(((long)firstY+secondY)/2));
    private void Forget(uint id){if(id==first)first=0;if(id==second)second=0;if(first==0&&second==0)cancelled=false;}
    private void Update(uint id,int x,int y){if(id==first){firstX=x;firstY=y;}else{secondX=x;secondY=y;}}
    public void Down(uint id,int x,int y,bool hit){
        if(id==0||Known(id))return;
        if(first!=0||second!=0){
            if(cancelled||second!=0||first==0){Cancel();abort();return;}
            second=id;secondX=x;secondY=y;Midpoint(5);return;
        }
        if(!hit)return;
        first=id;firstX=x;firstY=y;cancelled=false;forward(1,x,y);
    }
    public void Move(uint id,int x,int y){
        if(!Known(id)||cancelled)return;
        Update(id,x,y);
        if(second!=0)Midpoint(6);else forward(2,x,y);
    }
    public void Up(uint id,int x,int y){
        if(!Known(id))return;
        Update(id,x,y);
        if(!cancelled){
            if(second!=0){Midpoint(7);cancelled=true;}else forward(3,x,y);
        }
        Forget(id);
    }
    public void Lost(uint id){if(Known(id)){Cancel();Forget(id);}}
    public void Cancel(){if((first==0&&second==0)||cancelled)return;cancelled=true;forward(4,0,0);}
    public void Reset(){first=second=0;cancelled=false;}
    public void CancelAll(){Cancel();Reset();}
}
