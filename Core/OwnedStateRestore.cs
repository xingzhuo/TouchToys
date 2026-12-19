using System;
using System.Collections.Generic;
namespace TouchAssistant.Core;

// Restore only a state still owned by this process, then verify readback.
// Later external changes are preserved; the caller retains its journal on failure.
internal static class OwnedStateRestore {
    internal static bool TryRestore<T>(T original,T applied,T current,Action<T> write,Func<T> read){
        var equal=EqualityComparer<T>.Default;
        if(equal.Equals(current,original)||!equal.Equals(current,applied))return true;
        write(original);
        return equal.Equals(read(),original);
    }
}
