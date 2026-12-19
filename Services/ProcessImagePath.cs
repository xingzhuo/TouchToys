using System;
using System.Runtime.InteropServices;

namespace TouchAssistant.Services;

// Normal image paths need no large managed/marshaled character buffer.
// Keep the original 32768-character capacity for uncommon long paths.
internal static class ProcessImagePath
{
    private const int MaxCapacity=32768;
    [DllImport("kernel32",EntryPoint="QueryFullProcessImageNameW",ExactSpelling=true,SetLastError=true)]
    [return:MarshalAs(UnmanagedType.Bool)]
    private static extern unsafe bool Query(nint process,uint flags,char* path,ref uint length);

    internal static string Read(nint process)=>ReadCore(process,512);

    private static unsafe string ReadCore(nint process,int capacity)
    {
        char* small=stackalloc char[capacity];
        uint length=(uint)capacity;
        if(Query(process,0,small,ref length))return new string(small,0,(int)length);
        if(Marshal.GetLastWin32Error()!=122)return "";
        // QueryFullProcessImageName reports insufficient buffer for long paths.
        // Pin only the rare large fallback and preserve the previous upper bound.
        var large=new char[MaxCapacity];length=MaxCapacity;
        fixed(char* buffer=large)
            return Query(process,0,buffer,ref length)?new string(buffer,0,(int)length):"";
    }
#if DEBUG
    internal static string CheckFallback(nint process)=>ReadCore(process,2);
#endif
}