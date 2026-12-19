using System;
using System.Runtime.InteropServices;

namespace TouchAssistant.Native;

// Win32 headers map the pointer-sized APIs to LongW in 32-bit processes.
internal static class WindowLong
{
    internal static nint Get(nint window, int index) => IntPtr.Size == 8 ? Get64(window, index) : Get32(window, index);
    internal static nint Set(nint window, int index, nint value) => IntPtr.Size == 8 ? Set64(window, index, value) : Set32(window, index, unchecked((int)value));
    internal static bool TryGet(nint window,int index,out nint value){value=Get(window,index);return value!=0||Marshal.GetLastPInvokeError()==0;}
    internal static bool TrySet(nint window,int index,nint value){var previous=Set(window,index,value);return previous!=0||Marshal.GetLastPInvokeError()==0;}
    internal static nint Class(nint window, int index) => IntPtr.Size == 8 ? Class64(window, index) : unchecked((nint)Class32(window, index));
    [DllImport("user32", EntryPoint="GetWindowLongPtrW", SetLastError=true)] private static extern nint Get64(nint window, int index);
    [DllImport("user32", EntryPoint="GetWindowLongW", SetLastError=true)] private static extern int Get32(nint window, int index);
    [DllImport("user32", EntryPoint="SetWindowLongPtrW", SetLastError=true)] private static extern nint Set64(nint window, int index, nint value);
    [DllImport("user32", EntryPoint="SetWindowLongW", SetLastError=true)] private static extern int Set32(nint window, int index, int value);
    [DllImport("user32", EntryPoint="GetClassLongPtrW", SetLastError=true)] private static extern nint Class64(nint window, int index);
    [DllImport("user32", EntryPoint="GetClassLongW", SetLastError=true)] private static extern uint Class32(nint window, int index);
}
