using System;
using System.Threading;
using System.Threading.Tasks;
namespace TouchAssistant.Core;

// A posted UI action owns its lease from admission through actual callback
// completion, including asynchronous continuations. Closing does not execute
// an unstarted action, but cannot declare its queued callback retired early.
internal sealed class ActionDispatchLifetime
{
    private readonly AsyncWorkLifetime work=new();
    private int fault;
    internal bool Faulted=>Volatile.Read(ref fault)!=0;
    internal IDisposable? Enter()=>work.Enter();
    internal Task Close()=>work.Close();

    internal bool TryDispatch(Func<Action,bool>? enqueue,Func<Task> action,Action<Exception>? report=null){
        var lease=work.Enter();
        if(lease==null)return false;
        void Fail(Exception error){
            Interlocked.Exchange(ref fault,1);
            try{report?.Invoke(error);}catch{} // a reporter cannot abandon retirement
        }
        async void Invoke(){
            using(lease){
                try{if(!work.Closed)await action();}
                catch(Exception error){Fail(error);}
            }
        }
        if(enqueue==null){Invoke();return true;}
        try{
            if(enqueue(Invoke))return true;
            Fail(new InvalidOperationException("Host action dispatcher rejected an admitted callback."));
        }catch(Exception error){Fail(error);}
        // A rejected post is not a pending callback. A throwing dispatcher
        // remains sticky failed evidence even if it retained the delegate.
        lease.Dispose();
        return false;
    }
}

