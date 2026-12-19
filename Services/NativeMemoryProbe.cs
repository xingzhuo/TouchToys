#if DEBUG
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

namespace TouchAssistant.Services;

// Isolated memory diagnostics only. No heap mutation, trimming or forced GC.
internal static class NativeMemoryProbe
{
    [StructLayout(LayoutKind.Sequential)]
    private struct HeapSummaryData
    {
        internal uint Size;
        internal nuint Allocated,Committed,Reserved,MaxReserve;
    }
    [DllImport("kernel32",SetLastError=true)]
    private static extern uint GetProcessHeaps(uint count,[Out] nint[]? heaps);
    [DllImport("kernel32")]
    private static extern nint GetProcessHeap();
    [DllImport("kernel32",SetLastError=true)]
    [return:MarshalAs(UnmanagedType.Bool)]
    private static extern bool HeapSummary(nint heap,uint flags,ref HeapSummaryData data);
    [StructLayout(LayoutKind.Sequential)]
    private struct MemoryRegion
    {
        internal nint BaseAddress,AllocationBase;
        internal uint AllocationProtect;
        internal nuint RegionSize;
        internal uint State,Protect,Type;
    }
    [DllImport("kernel32",SetLastError=true)]
    private static extern nuint VirtualQuery(nint address,out MemoryRegion region,nuint size);
    internal static (ulong Allocated,ulong Committed) ReadDefaultHeap()
    {
        var summary=new HeapSummaryData{Size=(uint)Marshal.SizeOf<HeapSummaryData>()};
        if(!HeapSummary(GetProcessHeap(),0,ref summary))throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        return ((ulong)summary.Allocated,(ulong)summary.Committed);
    }
    internal static object Read(string stage)
    {
        uint count=GetProcessHeaps(0,null);
        var handles=new nint[count+32];
        uint received=GetProcessHeaps((uint)handles.Length,handles);
        var rows=new List<object>();
        ulong allocated=0,committed=0,reserved=0;int success=0;
        if(received<=handles.Length){
            for(int i=0;i<received;i++){
                var heap=handles[i];var summary=new HeapSummaryData{Size=(uint)Marshal.SizeOf<HeapSummaryData>()};
                if(HeapSummary(heap,0,ref summary)){
                    success++;allocated+=(ulong)summary.Allocated;committed+=(ulong)summary.Committed;reserved+=(ulong)summary.Reserved;
                    rows.Add(new{Heap=heap.ToInt64().ToString("X"),Default=heap==GetProcessHeap(),Allocated=(ulong)summary.Allocated,Committed=(ulong)summary.Committed,Reserved=(ulong)summary.Reserved});
                }else rows.Add(new{Heap=heap.ToInt64().ToString("X"),Error=Marshal.GetLastWin32Error()});
            }
        }
        ulong privateCommit=0,mappedCommit=0,imageCommit=0,privateReadWrite=0;
        int regions=0;var address=0UL;var size=(nuint)Marshal.SizeOf<MemoryRegion>();
        while(VirtualQuery((nint)address,out var region,size)!=0){
            ulong bytes=(ulong)region.RegionSize;if(bytes==0)break;
            if(region.State==0x1000){
                regions++;
                if(region.Type==0x20000){privateCommit+=bytes;if((region.Protect&0xff)==4)privateReadWrite+=bytes;}
                else if(region.Type==0x40000)mappedCommit+=bytes;
                else if(region.Type==0x1000000)imageCommit+=bytes;
            }
            ulong next=(ulong)region.BaseAddress+bytes;if(next<=address||next>long.MaxValue)break;address=next;
        }
        return new{Stage=stage,HeapCount=received,SuccessfulHeaps=success,HeapAllocated=allocated,HeapCommitted=committed,HeapReserved=reserved,
            PrivateCommitRegions=privateCommit,PrivateReadWrite=privateReadWrite,MappedCommit=mappedCommit,ImageCommit=imageCommit,CommittedRegions=regions,Heaps=rows};
    }
}
#endif