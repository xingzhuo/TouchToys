using System;
using System.Collections.Generic;
using System.Buffers.Binary;
namespace TouchAssistant.Native;

// One sequence and one contact ownership table across all gamepad HWNDs.
// Slot is the original capture window, not the current hit-test destination.
internal sealed class PresentationSlottedContacts {
    internal const int MaxSlots=128;
    internal readonly record struct Sample(int Slot,PresentationRawContacts.Sample Pointer,uint Generation=1){
        internal byte[] Encode(){
            var b=new byte[28];
            BinaryPrimitives.WriteInt32LittleEndian(b.AsSpan(0,4),Slot);
            Pointer.Encode().CopyTo(b,4);
            BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(24,4),Generation);
            return b;
        }
    }
    private readonly Dictionary<uint,int> owners=new();
    private readonly int slots;
    private readonly Func<Sample,bool> forward;
    private readonly Action abort;
    private uint sequence;
    private readonly uint generation;
    private bool stopped;
    internal PresentationSlottedContacts(int slots,Func<Sample,bool> forward,Action abort,uint generation=1){
        if(generation==0)throw new ArgumentOutOfRangeException(nameof(generation));
        if(slots is <1 or >MaxSlots)throw new ArgumentOutOfRangeException(nameof(slots));
        this.slots=slots;this.forward=forward;this.abort=abort;this.generation=generation;
    }
    internal IPresentationTouchContacts Window(int slot){
        if(slot<0||slot>=slots)throw new ArgumentOutOfRangeException(nameof(slot));
        return new View(this,slot);
    }
    private void Fail(){
        if(stopped)return;stopped=true;owners.Clear();abort();
    }
    private bool Emit(int slot,uint phase,uint id,int x,int y){
        if(stopped)return false;
        if(sequence==uint.MaxValue||x is <-1000000 or >1000000||y is <-1000000 or >1000000){Fail();return false;}
        if(!forward(new(slot,new(phase,++sequence,id,x,y),generation))){Fail();return false;}
        return !stopped;
    }
    private void Down(int slot,uint id,int x,int y,bool hit){
        if(stopped||!hit||id is 0 or >65535)return;
        if(owners.TryGetValue(id,out int owner)){if(owner!=slot)Fail();return;}
        if(owners.Count>=PresentationRawContacts.MaxContacts){Fail();return;}
        if(Emit(slot,1,id,x,y))owners.Add(id,slot);
    }
    private void Update(int slot,uint phase,uint id,int x,int y){
        if(stopped||!owners.TryGetValue(id,out int owner))return;
        if(owner!=slot){Fail();return;}
        if(Emit(slot,phase,id,x,y)&&phase==3)owners.Remove(id);
    }
    private void Cancel(int slot,uint? id=null){
        if(stopped)return;
        if(id.HasValue){
            if(!owners.TryGetValue(id.Value,out int owner))return;
            if(owner!=slot){Fail();return;}
        }else if(!owners.ContainsValue(slot))return;
        // Explicit cancellation is global, not tied to a control slot.
        if(Emit(-1,4,0,0,0))Fail();
    }
    internal bool Idle=>!stopped&&owners.Count==0;
    internal void Reset(){owners.Clear();stopped=true;}
    private sealed class View : IPresentationTouchContacts{
        private readonly PresentationSlottedContacts parent;
        private readonly int slot;
        internal View(PresentationSlottedContacts parent,int slot){this.parent=parent;this.slot=slot;}
        public void Down(uint id,int x,int y,bool hit)=>parent.Down(slot,id,x,y,hit);
        public void Move(uint id,int x,int y)=>parent.Update(slot,2,id,x,y);
        public void Up(uint id,int x,int y)=>parent.Update(slot,3,id,x,y);
        public void Lost(uint id)=>parent.Cancel(slot,id);
        public void Cancel()=>parent.Cancel(slot);
        public void CancelAll()=>Cancel();
        public void Reset()=>parent.Reset();
    }
}
