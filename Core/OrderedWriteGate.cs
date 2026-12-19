using System;
using System.Collections.Generic;

namespace TouchAssistant.Core;

// The launcher panel edits membership/order, not the mutable entry fields.
// A failed transaction remains pending even when the in-memory list was assigned.
internal struct OrderedWriteGate
{
    private bool pending;
    internal bool NeedsWrite<TItem,TEntry>(IReadOnlyList<TItem> desired,IReadOnlyList<TEntry> current,Func<TItem,TEntry> entry,bool force=false) where TEntry:class
    {
        if(force||pending||desired.Count!=current.Count)return true;
        for(int i=0;i<desired.Count;i++)if(!ReferenceEquals(entry(desired[i]),current[i]))return true;
        return false;
    }
    internal void Begin()=>pending=true;
    internal void Committed()=>pending=false;
}