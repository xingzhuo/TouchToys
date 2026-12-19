using System;
using System.Threading.Tasks;

namespace TouchAssistant.Core;

// One active pass, at most one accumulated follow-up mask. No worker or timer.
// Every waiter observes actual retirement of the admitted batch, not admission.
internal sealed class CoalescedRefresh
{
    private readonly object gate=new();
    private TaskCompletionSource? active;
    private int pending;

    internal Task Request(int flags,Func<int,Task> run,bool trailing=true)
    {
        TaskCompletionSource completion;
        lock(gate){
            if(active!=null){
                if(trailing)pending|=flags;
                return active.Task;
            }
            completion=active=new(TaskCreationOptions.RunContinuationsAsynchronously);
        }
        _=Drain(completion,flags,run);
        return completion.Task;
    }

    private async Task Drain(TaskCompletionSource completion,int flags,Func<int,Task> run)
    {
        Exception? failure=null;
        while(true){
            try{await run(flags);}catch(Exception error){failure??=error;}
            lock(gate){
                if(pending!=0){flags=pending;pending=0;continue;}
                active=null;
                break;
            }
        }
        if(failure!=null)completion.TrySetException(failure);
        else completion.TrySetResult();
    }
}
