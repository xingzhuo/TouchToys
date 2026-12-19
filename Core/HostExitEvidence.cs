using System;
using System.Collections.Generic;
using System.Linq;
namespace TouchAssistant.Core;

// Evidence only: a missing or failed required step cannot become success.
// A successful Dispose call is not equivalent to verified external release.
internal sealed class HostExitEvidence
{
    private readonly Dictionary<string,bool?> steps;
    internal HostExitEvidence(params string[] required){
        steps=required.ToDictionary(name=>name,_=>(bool?)null,StringComparer.Ordinal);
    }
    internal void Record(string name,bool confirmed){
        if(!steps.TryGetValue(name,out var previous))throw new ArgumentException("Unknown exit step.",nameof(name));
        steps[name]=previous==false?false:confirmed;
    }
    internal bool Confirmed=>steps.Values.All(value=>value==true);
    internal bool ConfirmedExcept(params string[] pending)=>steps.All(pair=>pending.Contains(pair.Key,StringComparer.Ordinal)||pair.Value==true);
    internal string Describe()=>string.Join("; ",steps.Select(pair=>pair.Key+"="+(pair.Value==true?"Confirmed":pair.Value==false?"Unconfirmed":"Missing")));
}
