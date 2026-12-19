using System;
using System.Collections.Generic;
using System.Linq;
using TouchAssistant.Services;

namespace TouchAssistant.Native;

// Runtime-only state: never persist a pressed key across an app restart.
internal sealed class HeldKeys : IDisposable
{
    private readonly Action<IReadOnlyList<int>,bool> send;
    private int[] keys=Array.Empty<int>();
    public bool Active=>keys.Length>0;
    public HeldKeys(Action<IReadOnlyList<int>,bool>? sender=null)=>send=sender??SystemControl.SetKeysHeld;
    public void Press(IEnumerable<int> values)
    {
        Release();var next=values.Distinct().ToArray();
        if(next.Length==0||next.Any(k=>k<=0||(k>=256&&(k<0x201||k>0x205))))throw new InvalidOperationException("此功能不支持持续按住，请绑定键盘按键。");
        keys=next;
        try{send(keys,true);}catch{Release();throw;}
    }
    public void Release(){if(!Active)return;send(keys,false);keys=Array.Empty<int>();}
    public void Dispose()=>Release();
}
