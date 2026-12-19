using System;
using System.Runtime;
namespace TouchAssistant.Core;
// Relay-thread-owned scope, not a process-lifetime GC mode change.
// Do not override a NoGCRegion or a mode another component owns.
internal sealed class TouchGcLatency
{
    readonly Func<GCLatencyMode> read;
    readonly Action<GCLatencyMode> write;
    GCLatencyMode? saved;
    internal TouchGcLatency():this(()=>GCSettings.LatencyMode,value=>GCSettings.LatencyMode=value){}
    internal TouchGcLatency(Func<GCLatencyMode> read,Action<GCLatencyMode> write){this.read=read;this.write=write;}
    internal void Enter(){
        if(saved.HasValue)return;
        var mode=read();
        if(mode is GCLatencyMode.NoGCRegion or GCLatencyMode.SustainedLowLatency)return;
        try{write(GCLatencyMode.SustainedLowLatency);saved=mode;}
        catch(InvalidOperationException){/* a concurrent GC region owns the policy */}
    }
    internal void Exit(){
        if(saved is not {} previous)return;
        saved=null;
        if(read()!=GCLatencyMode.SustainedLowLatency)return;
        try{write(previous);}
        catch(InvalidOperationException){/* runtime changed policy in the meantime */}
    }
}