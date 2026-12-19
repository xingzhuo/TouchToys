using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using TouchAssistant.Services;

internal static class ProcessImagePathChecks
{
    [DllImport("kernel32")]private static extern nint OpenProcess(uint access,bool inherit,uint pid);
    [DllImport("kernel32")]private static extern bool CloseHandle(nint handle);
    [DllImport("kernel32",CharSet=CharSet.Unicode)]private static extern bool QueryFullProcessImageName(nint process,uint flags,StringBuilder path,ref uint length);
    private static string Original(nint process){
        var path=new StringBuilder(32768);uint length=(uint)path.Capacity;
        return QueryFullProcessImageName(process,0,path,ref length)?path.ToString():"";
    }
    internal static int Run(){
        var handles=new List<nint>();
        try{
            foreach(var process in Process.GetProcesses())using(process){
                var h=OpenProcess(0x1000,false,(uint)process.Id);if(h!=0)handles.Add(h);
            }
            if(handles.Count<2)throw new Exception("Insufficient process handles");
            int successes=0,fallback=0;
            foreach(var h in handles){
                string before=Original(h),after=ProcessImagePath.Read(h);
                if(before!=after)throw new Exception("Image path mismatch");
                if(before.Length>0)successes++;
#if DEBUG
                if(before!=ProcessImagePath.CheckFallback(h))throw new Exception("Long path fallback mismatch");
                if(before.Length>1)fallback++;
#endif
            }
            if(ProcessImagePath.Read(0)!=""||Original(0)!="")throw new Exception("Invalid handle behavior mismatch");
            var results=new List<object>();
            foreach(bool candidate in new[]{false,true,false,true}){
                // Warm both paths before sampling. Retain the same process handles.
                foreach(var h in handles){_=ProcessImagePath.Read(h);_=Original(h);}
                long start=GC.GetAllocatedBytesForCurrentThread();var watch=Stopwatch.StartNew();
                int queried=0,totalChars=0;
                for(int i=0;i<16;i++)foreach(var h in handles){
                    var actual=candidate?ProcessImagePath.Read(h):Original(h);totalChars+=actual.Length;queried++;
                }
                results.Add(new{Candidate=candidate,Queries=queried,TotalChars=totalChars,AllocatedBytes=GC.GetAllocatedBytesForCurrentThread()-start,Milliseconds=watch.Elapsed.TotalMilliseconds});
            }
            Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(new{Result="PASS",Handles=handles.Count,Successes=successes,FallbackChecks=fallback,Results=results}));
            return 0;
        }catch(Exception error){Console.Error.WriteLine(error);return 1;}
        finally{foreach(var h in handles)CloseHandle(h);}
    }
}