using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
namespace TouchAssistant.Core;

// Cancellation is intent only. The owner invokes callbacks once, newest first;
// only actual lease retirement completes the drain. No polling or worker.
internal sealed class UiExitLifetime
{
    private readonly object gate=new();
    private readonly AsyncWorkLifetime work=new();
    private readonly List<Lease> active=new();
    private bool closing;
    private int fault;
    internal bool Closed {get{lock(gate)return closing;}}
    internal bool Faulted=>Volatile.Read(ref fault)!=0;
    internal void RecordFailure()=>Interlocked.Exchange(ref fault,1);
    internal IDisposable? Enter(Action? cancel=null){
        lock(gate){
            if(closing)return null;
            var lease=new Lease(this,work.Enter()!,cancel);
            active.Add(lease);return lease;
        }
    }
    internal Task Close(){
        Lease[] pending;
        Task drain;
        lock(gate){
            drain=work.Close();
            if(closing)return drain;
            closing=true;pending=active.ToArray();
        }
        for(int i=pending.Length-1;i>=0;i--){
            try{pending[i].RequestCancel();}
            catch{RecordFailure();}
        }
        return drain;
    }
    private void Remove(Lease value){lock(gate)active.Remove(value);}
    private sealed class Lease(UiExitLifetime owner,IDisposable activity,Action? cancel):IDisposable{
        private IDisposable? work=activity;
        internal void RequestCancel(){if(Volatile.Read(ref work)!=null)cancel?.Invoke();}
        public void Dispose(){
            var value=Interlocked.Exchange(ref work,null);
            if(value==null)return;
            owner.Remove(this);value.Dispose();
        }
    }
}
