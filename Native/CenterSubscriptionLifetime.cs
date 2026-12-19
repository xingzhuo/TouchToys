using System;
using System.Threading.Tasks;
namespace TouchAssistant.Native;

// UI-dispatcher confined. A close may begin while a subscription reply is
// outstanding. Retain the handshake until its token is known; never treat an
// ambiguous transport failure as proof that the native scope does not exist.
internal sealed class CenterSubscriptionLifetime {
    private Task<Guid>? admission;
    private bool closing;
    internal bool Closing=>closing;
    internal Task<Guid> Begin(Func<Task<Guid>> subscribe){
        if(closing)return Task.FromResult(Guid.Empty);
        return admission??=subscribe();
    }
    internal async Task<bool> ReleaseAsync(Func<Guid,Task<bool>> release,TimeSpan budget){
        closing=true;
        if(admission==null)return true;
        try{
            var token=await admission.WaitAsync(budget);
            if(token==Guid.Empty)return false;
            return await release(token);
        }catch(Exception error)when(error is TimeoutException or OperationCanceledException or System.IO.IOException or UnauthorizedAccessException){return false;}
    }
}