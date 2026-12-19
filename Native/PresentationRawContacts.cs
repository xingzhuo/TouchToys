using System;
using System.Collections.Generic;
using System.Buffers.Binary;
namespace TouchAssistant.Native;

// Preserves the individual WM_POINTER IDs for controls that cannot use a
// midpoint (pad pinch/swipe, independent buttons). No gesture interpretation.
internal sealed class PresentationRawContacts : IPresentationTouchContacts {
    internal const int MaxContacts=8;
    internal readonly record struct Sample(uint Phase,uint Sequence,uint Id,int X,int Y) {
        internal byte[] Encode(){
            var b=new byte[20];
            BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(0,4),Phase);
            BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(4,4),Sequence);
            BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(8,4),Id);
            BinaryPrimitives.WriteInt32LittleEndian(b.AsSpan(12,4),X);
            BinaryPrimitives.WriteInt32LittleEndian(b.AsSpan(16,4),Y);
            return b;
        }
    }
    private readonly HashSet<uint> ids=new();
    private readonly Func<Sample,bool> forward;
    private readonly Action abort;
    private uint sequence;
    private bool failed;
    internal PresentationRawContacts(Func<Sample,bool> forward,Action abort){this.forward=forward;this.abort=abort;}
    private void Fail(){if(failed)return;failed=true;ids.Clear();abort();}
    private bool Emit(uint phase,uint id,int x,int y){
        if(failed)return false;
        if(sequence==uint.MaxValue||x is <-1000000 or >1000000||y is <-1000000 or >1000000){Fail();return false;}
        if(!forward(new(phase,++sequence,id,x,y))){Fail();return false;}
        return true;
    }
    public void Down(uint id,int x,int y,bool hit){
        if(failed||!hit||id==0||id>65535||ids.Contains(id))return;
        if(ids.Count>=MaxContacts){Fail();return;}
        if(Emit(1,id,x,y))ids.Add(id);
    }
    public void Move(uint id,int x,int y){if(ids.Contains(id))Emit(2,id,x,y);}
    public void Up(uint id,int x,int y){if(ids.Contains(id)&&Emit(3,id,x,y))ids.Remove(id);}
    public void Lost(uint id){if(ids.Contains(id))Cancel();}
    public void Cancel(){
        if(failed||ids.Count==0)return;
        if(Emit(4,0,0,0))Fail(); // loss ends the scope; never restart with remaining fingers
    }
    public void CancelAll()=>Cancel();
    public void Reset(){ids.Clear();failed=true;} // end-of-scope only; never reuse sequence
}
