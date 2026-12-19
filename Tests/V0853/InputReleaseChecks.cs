using TouchAssistant.Native;

// Transport fixture: only records packets; never invokes the real SendInput.
internal static class InputReleaseChecks {
    [System.Runtime.InteropServices.DllImport("user32")] private static extern nint OpenInputDesktop(uint flags,bool inherit,uint access);
    [System.Runtime.InteropServices.DllImport("user32")] private static extern bool CloseDesktop(nint handle);
    [System.Runtime.InteropServices.DllImport("user32",CharSet=System.Runtime.InteropServices.CharSet.Unicode)] private static extern bool GetUserObjectInformation(nint handle,int index,System.Text.StringBuilder value,int bytes,out int needed);
    private static bool LegacyDesktopRead(out int bytes){
        bytes=0;
        var h=OpenInputDesktop(0,false,1);if(h==0)return false;
        bool ordinary=false;
        try{var name=new System.Text.StringBuilder(256);ordinary=GetUserObjectInformation(h,2,name,512,out bytes)&&string.Equals(name.ToString(),"Default",StringComparison.OrdinalIgnoreCase);}
        finally{if(!CloseDesktop(h))throw new Exception("fixture desktop handle close failed");}
        if(!ordinary)return false;
        var foreground=Win32.GetForegroundWindow();
        if(foreground==0)return true;
        Win32.GetWindowThreadProcessId(foreground,out uint pid);
        try{using var process=System.Diagnostics.Process.GetProcessById((int)pid);return !string.Equals(process.ProcessName,"consent",StringComparison.OrdinalIgnoreCase);}
        catch(ArgumentException){return true;}catch(InvalidOperationException){return true;}catch(System.ComponentModel.Win32Exception){return true;}
    }
    internal static int Run(){
        List<Win32.INPUT[]> batches=new();Queue<uint> returns=new();
        var input=new GamepadKeyboard(packets=>{batches.Add(packets.ToArray());return returns.Count==0?(uint)packets.Length:returns.Dequeue();});
        void Check(bool condition,string name){if(!condition)throw new Exception(name);Console.WriteLine("PASS "+name);}
        void ExpectFault(Action action){try{action();throw new Exception("partial delivery accepted");}catch(InvalidOperationException){}}
        try{
            input.Send(new[]{0x201},true);input.ReleaseTracked(new[]{0x201,0x202});
            Check(batches.Count==2&&batches[1].Length==1&&batches[1][0].data.mi.dwFlags==4,"release only accepted mouse-down");
            input.ReleaseTracked(new[]{0x201,0x202});Check(batches.Count==2,"unowned release emits no packet");
            returns.Enqueue(1);returns.Enqueue(0);
            ExpectFault(()=>input.Send(new[]{0x201,0x202,0x204},true));
            Check(batches[3].Length==1&&batches[3][0].data.mi.dwFlags==4,"partial down compensates only delivered prefix");
            input.ReleaseTracked(new[]{0x202,0x201});
            Check(batches[4].Length==1&&batches[4][0].data.mi.dwFlags==4,"failed compensation retained for later release");
            input.ReleaseTracked(new[]{0x201,0x202});Check(batches.Count==5,"successful compensation retires ownership");
            input.Send(new[]{0x201,0x202},true);returns.Enqueue(1);
            ExpectFault(()=>input.ReleaseTracked(new[]{0x201,0x202}));
            input.ReleaseTracked(new[]{0x201,0x202});
            Check(batches[6].Length==2&&batches[6][0].data.mi.dwFlags==16&&batches[7].Length==1&&batches[7][0].data.mi.dwFlags==4,"partial up retains only not-yet-released key");
            input.Send(new[]{0x204},true);input.ReleaseTracked(new[]{0x204});Check(batches.Count==9,"wheel pulse never tracked as held");
            uint pending=SideEdgeMouseRelay.ApplyPostedButton(0,0x201,1,true);
            pending=SideEdgeMouseRelay.ApplyPostedButton(pending,0x204,3,true);
            Check(pending==3,"multiple accepted forwarded downs retained");
            pending=SideEdgeMouseRelay.ApplyPostedButton(pending,0x202,2,false);
            Check(pending==3,"failed forwarded up preserves pending down");
            pending=SideEdgeMouseRelay.ApplyPostedButton(pending,0x202,2,true);
            pending=SideEdgeMouseRelay.ApplyPostedButton(pending,0x205,0,true);
            Check(pending==0,"accepted matching forwarded ups retire sequence");
            pending=SideEdgeMouseRelay.ApplyPostedButton(0,0x20B,2u<<16,true);
            Check(pending==16&&SideEdgeMouseRelay.ApplyPostedButton(pending,0x20C,2u<<16,true)==0,"XBUTTON2 identity preserved");
            unsafe{Check(sizeof(Win32.INPUT)==Win32.InputSize&&Win32.InputSize==(IntPtr.Size==8?40:28),"native INPUT size matches interop layout");}
            // Separate transport with no recording allocation. No real SendInput
            // calls: verify the exact packet count and flags in the span.
            int frames=0;bool valid=true;
            var hot=new GamepadKeyboard(packets=>{
                frames++;
                valid&=packets.Length==1&&packets[0].type==0&&packets[0].data.mi.dwFlags==2;
                return (uint)packets.Length;
            });
            int[] held={0x201};
            hot.Send(held,true);hot.Send(held,true);
            var watch=System.Diagnostics.Stopwatch.StartNew();
            long bytes=GC.GetAllocatedBytesForCurrentThread();
            for(int i=0;i<100000;i++)hot.Send(held,true);
            watch.Stop();
            long allocated=GC.GetAllocatedBytesForCurrentThread()-bytes;
            Check(valid&&frames==100002&&allocated==0,"100000 held mouse packets without per-message allocation");
            Console.WriteLine($"PACKET_HOTPATH frames=100000 allocated={allocated} elapsedMs={watch.Elapsed.TotalMilliseconds:F3}");
            // Large configuration: exercise heap fallback independently, and
            // confirm down order/reverse release order with wheel filtered.
            var large=Enumerable.Range(0,40).Select(i=>i%2==0?0x201:0x202).Append(0x204).ToArray();
            var largeBatches=new List<Win32.INPUT[]>();
            var largeSender=new GamepadKeyboard(packets=>{largeBatches.Add(packets.ToArray());return (uint)packets.Length;});
            largeSender.Send(large,true);largeSender.ReleaseTracked(large);
            Check(largeBatches.Count==2&&largeBatches[0].Length==41&&largeBatches[0][40].data.mi.dwFlags==0x800&&largeBatches[1].Length==40&&largeBatches[1][0].data.mi.dwFlags==16&&largeBatches[1][39].data.mi.dwFlags==4,"large batch fallback preserves count, down order and reverse release");
            Check(InputDesktopState.OrdinaryName("Default\0".AsSpan())&&InputDesktopState.OrdinaryName("dEfAuLt\0".AsSpan())&&!InputDesktopState.OrdinaryName("Winlogon\0".AsSpan())&&!InputDesktopState.OrdinaryName("DefaultX\0".AsSpan())&&!InputDesktopState.OrdinaryName("Default".AsSpan()),"desktop name span rejects wrong or unterminated desktop");
            var before=Win32.GetForegroundWindow();
            bool oldDesktop=LegacyDesktopRead(out int needed);
            bool newDesktop=InputDesktopState.CanInteract();
            bool afterDesktop=LegacyDesktopRead(out _);
            var after=Win32.GetForegroundWindow();
            if(before==after&&oldDesktop==afterDesktop)
                Check(newDesktop==oldDesktop&&InputDesktopState.ReleaseConfirmed,"read-only actual desktop query matches prior query");
            else Console.WriteLine("Desktop changed during read-only comparison; live parity not asserted.");
            Console.WriteLine($"DESKTOP_READ allowed={newDesktop} legacyBytes={needed}");
            return 0;
        }catch(Exception error){Console.Error.WriteLine(error);return 1;}
    }
}
