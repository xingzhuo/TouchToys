using System.Runtime.InteropServices;
namespace TouchAssistant.Native;
internal static class InputPackets
{
    [DllImport("user32")]private static extern uint MapVirtualKey(uint code,uint kind);
    public static Win32.INPUT Build(int key,bool up)
    {
        if(key is >=0x201 and <=0x205){uint flags=key switch{0x201=>up?4u:2u,0x202=>up?16u:8u,0x203=>up?64u:32u,_=>0x800};return new(){type=0,data=new(){mi=new(){dwFlags=flags,mouseData=key==0x204?120u:key==0x205?unchecked((uint)-120):0}}};}
        return GamepadKeyboard.Build(key,MapVirtualKey((uint)key,4),true,up);
    }
    public static Win32.INPUT Release(Win32.INPUT input){if(input.type==1)input.data.ki.dwFlags|=2;else input.data.mi.dwFlags=input.data.mi.dwFlags switch{2=>4,8=>16,32=>64,_=>0};return input;}
}
