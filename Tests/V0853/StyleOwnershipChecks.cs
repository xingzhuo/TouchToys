using TouchAssistant.Native;
internal static class StyleOwnershipChecks {
    internal static int Run(){
        nint window=0;
        void Check(bool ok,string label){if(!ok)throw new Exception(label);Console.WriteLine("PASS "+label);}
        try{
            window=Win32.CreateWindowEx(0,"STATIC","TouchToys hidden style fixture",0x80000000,0,0,1,1,0,0,Win32.GetModuleHandle(null),0);
            Check(window!=0&&!Win32.IsWindowVisible(window),"hidden style fixture");
            Check(WindowLong.TryGet(window,-20,out var original),"read initial extended style");
            Check(WindowLong.TrySet(window,-20,0)&&WindowLong.TryGet(window,-20,out var zero)&&zero==0,"valid zero style read/write");
            var lease=new WindowPassthroughBit(window);
            Check(lease.Apply()&&lease.Owned&&WindowLong.TryGet(window,-20,out var applied)&&applied==0x20,"owned transparent bit readback");
            Check(WindowLong.TrySet(window,-20,0xA0)&&lease.Restore()&&!lease.Owned&&WindowLong.TryGet(window,-20,out var restored)&&restored==0x80,"restore preserves unrelated style change");
            Check(WindowLong.TrySet(window,-20,0xA0)&&lease.Apply()&&!lease.Owned&&lease.Restore()&&WindowLong.TryGet(window,-20,out var borrowed)&&borrowed==0xA0,"preexisting transparent bit is not removed");
            Check(WindowLong.TrySet(window,-20,original),"fixture style restored");
            Check(!WindowLong.TryGet(0,-20,out _)&&!WindowLong.TrySet(0,-20,0),"invalid HWND fails checked style access");
            Check(Win32.DestroyWindow(window),"fixture destroyed");window=0;return 0;
        }catch(Exception e){Console.Error.WriteLine(e);return 1;}
        finally{if(window!=0)Win32.DestroyWindow(window);}
    }
}
