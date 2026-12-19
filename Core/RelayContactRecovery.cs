using System.Collections.Generic;

namespace TouchAssistant.Core;

// After releasing capture GetPointerInfo may keep returning a cached frame.
// Fresh frames keep the wait alive; an unchanged frame must not block forever.
internal sealed class RelayContactRecovery
{
    private readonly Dictionary<uint,(uint Frame,long Changed)> contacts=new();
    internal void Clear()=>contacts.Clear();
    internal bool Wait(uint id,uint frame,long now)
    {
        if(!contacts.TryGetValue(id,out var old)||old.Frame!=frame){contacts[id]=(frame,now);return true;}
        return now-old.Changed<5000;
    }
}
