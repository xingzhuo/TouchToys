using System;
using TouchAssistant.Core;
namespace TouchAssistant.Native;

// The overlay owns this lease, and disposes it before destroying its HWND.
internal sealed class WindowPassthroughBit
{
    private readonly nint window;
    private readonly uint thread,process;
    private readonly TemporaryStyleBit bit=new(0x20);
    internal bool Owned=>bit.Owned;
    internal WindowPassthroughBit(nint window){this.window=window;thread=Win32.GetWindowThreadProcessId(window,out process);}
    private bool Current(){return thread!=0&&process==(uint)Environment.ProcessId&&Win32.GetWindowThreadProcessId(window,out var pid)==thread&&pid==process;}
    private long? Read()=>Current()&&WindowLong.TryGet(window,-20,out var value)?value.ToInt64():null;
    private bool Write(long value)=>Current()&&WindowLong.TrySet(window,-20,(nint)value);
    internal bool Apply()=>bit.Apply(Read,Write);
    internal bool Restore()=>bit.Restore(Read,Write);
}
