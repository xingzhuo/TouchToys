using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using TouchAssistant.Services;
namespace TouchAssistant.Native;
internal sealed class GamepadKeyboard
{
    [DllImport("user32",EntryPoint="SendInput",SetLastError=true)]private static extern unsafe uint SendInput(uint count,Win32.INPUT* inputs,int size);
    internal delegate uint PacketDelivery(ReadOnlySpan<Win32.INPUT> packets);
    private readonly PacketDelivery? testDelivery;
    internal GamepadKeyboard(PacketDelivery? delivery=null){testDelivery=delivery;}
    private unsafe uint Deliver(ReadOnlySpan<Win32.INPUT> packets){
        if(testDelivery!=null)return testDelivery(packets);
        fixed(Win32.INPUT* first=packets)return SendInput((uint)packets.Length,first,sizeof(Win32.INPUT));
    }
    private readonly Dictionary<int,Win32.INPUT> active=new();private uint cachedPid;private string cachedProcess="";
    public bool ScanCodes {get;set;}=true;
    internal static Win32.INPUT Build(int key,uint scan,bool scanCodes,bool up){bool extended=(scan&0xff00)==0xe000||key is 0x21 or 0x22 or 0x23 or 0x24 or 0x25 or 0x26 or 0x27 or 0x28 or 0x2d or 0x2e or 0xa3 or 0xa5 or 0x5b or 0x5c or 0x6f;bool use=scanCodes&&(scan&255)!=0&&key!=0x13;return new(){type=1,data=new(){ki=new(){wVk=use?(ushort)0:(ushort)key,wScan=use?(ushort)(scan&255):(ushort)0,dwFlags=(up?2u:0)|(extended?1u:0)|(use?8u:0)}}};}
    // Called only on the ordered sender worker after admission has closed.
    internal bool ReleaseTrackedForHostExit(){if(active.Count==0)return true;if(DesktopVisibility.Locked||!InputDesktopState.CanInteract())return false;Send(active.Keys.ToArray(),false);return active.Count==0;}
    internal void ReleaseTracked(IReadOnlyList<int> keys)=>SendCore(keys,false,true);
    public void Send(IReadOnlyList<int> keys,bool down)=>SendCore(keys,down,false);
    private void SendCore(IReadOnlyList<int> keys,bool down,bool trackedOnly){
        // Typical physical button/chord batches fit on the stack; large user
        // mappings fall back to exact-sized managed storage, not a fixed limit.
        int count=keys.Count;
        Span<int> sequence=count<=32?stackalloc int[count]:new int[count];
        Span<Win32.INPUT> inputs=count<=32?stackalloc Win32.INPUT[count]:new Win32.INPUT[count];
        int filled=0;
        for(int i=0;i<count;i++){
            int key=keys[down?i:count-1-i];
            if(!down&&(key is 0x204 or 0x205))continue;
            bool tracked=active.TryGetValue(key,out var packet);
            if(trackedOnly&&!tracked)continue;
            if(!tracked)packet=InputPackets.Build(key,false);
            sequence[filled]=key;
            inputs[filled++]=down?packet:InputPackets.Release(packet);
        }
        if(filled==0)return;
        uint sent=Deliver(inputs[..filled]);int error=Marshal.GetLastWin32Error();
        int accepted=(int)Math.Min(sent,(uint)filled);
        for(int i=0;i<accepted;i++){
            int key=sequence[i];
            if(down&&key is not (0x204 or 0x205))active[key]=inputs[i];
            else if(!down)active.Remove(key);
        }
        if(sent==(uint)filled)return;
        Win32.GetWindowThreadProcessId(Win32.GetForegroundWindow(),out var pid);
        if(pid!=cachedPid){cachedPid=pid;cachedProcess="";try{using var target=System.Diagnostics.Process.GetProcessById((int)pid);cachedProcess=target.ProcessName;}catch{}}
        Diagnostics.State("Gamepad.Input",$"Mode={(ScanCodes?"ScanCode":"VirtualKey")}; Down={down}; Count={filled}; Sent={sent}; Error={error}; Target={cachedProcess}; Pid={pid}");
        if(down){
            // Reuse the same storage for compensation, in reverse accepted order.
            // Compact from the end into a separate bounded span to avoid aliasing
            // the accepted sequence before its keys have been read.
            Span<int> retiredKeys=accepted<=32?stackalloc int[accepted]:new int[accepted];
            int n=0;
            for(int i=accepted-1;i>=0;i--){
                int key=sequence[i];
                if(!active.TryGetValue(key,out var packet))continue;
                retiredKeys[n]=key;inputs[n++]=InputPackets.Release(packet);
            }
            if(n!=0){
                uint retired=Deliver(inputs[..n]);
                for(int i=0;i<Math.Min(retired,(uint)n);i++)active.Remove(retiredKeys[i]);
            }
        }
        throw new InvalidOperationException("Windows 未完整接收摇杆按键，请检查游戏和 TouchToys 的权限是否一致。");
    }
}
