using System.Runtime.InteropServices;
using TouchAssistant.Native;

var hwnd=CreateWindowEx(0,"STATIC","",0,0,0,1,1,0,0,0,0);
if(hwnd==0)throw new Exception("Create test window failed: "+Marshal.GetLastPInvokeError());
try{
    nint value=IntPtr.Size==8?unchecked((nint)0x1234567887654321L):unchecked((nint)0x87654321);
    WindowLong.Set(hwnd,-21,value);
    if(WindowLong.Get(hwnd,-21)!=value)throw new Exception("Pointer-sized user data did not round trip");
    var style=WindowLong.Get(hwnd,-20);WindowLong.Set(hwnd,-20,style|0x80);
    if((WindowLong.Get(hwnd,-20)&0x80)==0)throw new Exception("Extended style did not round trip");
    _=WindowLong.Class(hwnd,-14);
    _=WindowLong.Get(0,-20);
    if(Marshal.GetLastPInvokeError()!=1400)throw new Exception("Native error was not preserved");
    Console.WriteLine($"PASS: {RuntimeInformation.ProcessArchitecture}, pointer data, window style, class entry and error propagation");
}finally{DestroyWindow(hwnd);}
[DllImport("user32",CharSet=CharSet.Unicode,SetLastError=true)]static extern nint CreateWindowEx(uint ex,string cls,string title,uint style,int x,int y,int width,int height,nint parent,nint menu,nint module,nint param);
[DllImport("user32")]static extern bool DestroyWindow(nint hwnd);
