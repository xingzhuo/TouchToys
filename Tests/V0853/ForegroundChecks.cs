using System.Reflection;
using TouchAssistant.Native;

// No windows, foreground changes, input injection or user configuration.
internal static class ForegroundChecks {
    internal static int Run(){
        const BindingFlags flags=BindingFlags.NonPublic|BindingFlags.Static;
        var field=typeof(ForegroundEvents).GetField("hook",flags)!;
        nint Hook()=>(nint)field.GetValue(null)!;
        var changed=typeof(ForegroundEvents).GetMethod("Changed",flags)!;
        void Notify(nint hook,int obj=0)=>changed.Invoke(null,new object[]{hook,3u,(nint)0,obj,0,0u,0u});
        void Check(bool ok,string name){if(!ok)throw new Exception(name);Console.WriteLine("PASS "+name);}
        int a=0,b=0,c=0;
        try{
            using var first=ForegroundEvents.Subscribe(_=>a++);
            var h=Hook();Check(h!=0,"actual first WinEvent hook installed");
            using var second=ForegroundEvents.Subscribe(_=>b++);
            using var third=ForegroundEvents.Subscribe(_=>c++);
            Check(Hook()==h,"three consumers share one hook");
            Notify(h,1);Check(a==0&&b==0&&c==0,"non-window event ignored");
            Notify(h);Check(a==1&&b==1&&c==1,"one event delivered to each observer");
            second.Dispose();Notify(h);Check(a==2&&b==1&&c==2&&Hook()==h,"unsubscribe preserves other observers");
            first.Dispose();third.Dispose();
            Check(Hook()==0,"last subscriber unhooks actual WinEvent handle");
            Notify(h);Check(a==2&&b==1&&c==2,"late callback ignored after release");
            using(var next=ForegroundEvents.Subscribe(_=>a++)){
                Check(Hook()!=0,"new session can subscribe");
                Notify(Hook());Check(a==3&&b==1&&c==2,"disposed observers not restored");
            }
            Check(Hook()==0,"new session also releases hook");return 0;
        }catch(Exception e){Console.Error.WriteLine(e);return 1;}
    }
}