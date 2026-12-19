using System.Diagnostics;
using System.Runtime.InteropServices;
using TouchAssistant.Native;
class Fixture:Form {
 int downs,ups;
 protected override void WndProc(ref Message m){if(m.Msg==0x201)downs++;if(m.Msg==0x202)ups++;if(m.Msg==0x8001){m.Result=(nint)(downs*100+ups);return;}base.WndProc(ref m);}
}
class Program {
 [DllImport("user32",CharSet=CharSet.Unicode)]static extern nint FindWindow(string? cls,string title);
 [DllImport("user32")]static extern bool SetLayeredWindowAttributes(nint h,uint key,byte a,uint f);
 [DllImport("user32")]static extern bool SetCursorPos(int x,int y);
 [DllImport("user32")]static extern nint SendMessage(nint h,uint m,nuint w,nint l);
 [DllImport("user32")]static extern nint SetMessageExtraInfo(nint v);
 static nint Route(nint h,uint m,nuint w,nint l,SideEdgeMouseRelay? relay){if(m>=0x200&&m<=0x20e)Console.WriteLine($"overlay mouse {m:X}");return relay?.Handle(m,w,l)==true?0:Win32.DefWindowProc(h,m,w,l);} static void Pump(){var end=DateTime.UtcNow.AddMilliseconds(150);while(DateTime.UtcNow<end){Application.DoEvents();Thread.Sleep(1);}}
 static void Check(bool b,string m){if(!b)throw new Exception(m);Console.WriteLine("PASS "+m);}
 [STAThread]static int Main(string[] args){
 Application.SetHighDpiMode(HighDpiMode.PerMonitorV2);
 if(args.Length>0){Application.Run(new Fixture{Text=string.Join(" ",args),StartPosition=FormStartPosition.Manual,Bounds=new(150,150,400,300)});return 0;}
 Win32.GetCursorPos(out var old);string title="TouchToys mouse relay fixture "+Environment.ProcessId;
 using var child=Process.Start(new ProcessStartInfo(Environment.ProcessPath!,title){UseShellExecute=false})!;
 SideEdgeMouseRelay? relay=null;nint overlay=0;
 Win32.WndProc proc=(h,m,w,l)=>Route(h,m,w,l,relay);
 try{
 nint target=0;for(int i=0;i<30&&target==0;i++){Pump();target=FindWindow(null,title);}Check(target!=0,"separate-process fixture ready");
 var cls=new Win32.WNDCLASS{hInstance=Win32.GetModuleHandle(null),lpfnWndProc=proc,lpszClassName="TT.MouseRelay.Check"};Win32.RegisterClass(ref cls);
 overlay=Win32.CreateWindowEx(0x08080088,cls.lpszClassName,"relay",0x80000000,200,220,20,100,0,0,cls.hInstance,0);
 SetLayeredWindowAttributes(overlay,0,1,2);relay=new(overlay);Win32.ShowWindow(overlay,4);SetCursorPos(210,250);Pump();
 var click=new[]{new Win32.INPUT{data=new(){mi=new(){dwFlags=2}}},new Win32.INPUT{data=new(){mi=new(){dwFlags=4}}}};
 Check(Win32.SendInput(2,click,Marshal.SizeOf<Win32.INPUT>())==2,"mouse input sent to isolated overlay");Pump();
 Console.WriteLine($"received={SendMessage(target,0x8001,0,0)}");Check(SendMessage(target,0x8001,0,0)==101,"first down/up reaches underlying process exactly once");
 Check((WindowLong.Get(overlay,-20).ToInt64()&0x20)==0,"touch target restored after mouse click");
 var extra=SetMessageExtraInfo(unchecked((nint)0xff515700));try{SendMessage(overlay,0x201,1,0);SendMessage(overlay,0x202,0,0);}finally{SetMessageExtraInfo(extra);}Pump();
 Check(SendMessage(target,0x8001,0,0)==101,"touch-promoted mouse is not replayed");
 Check(!relay.Handle(0x246,1)&&!relay.Handle(0x240,1),"pointer and WM_TOUCH stay on gesture path");
 Win32.SendInput(2,click,Marshal.SizeOf<Win32.INPUT>());Pump();Check(SendMessage(target,0x8001,0,0)==202,"click after idle reaches underlying process exactly once");return 0;
 }catch(Exception e){Console.Error.WriteLine(e);return 1;}finally{relay?.Dispose();if(overlay!=0)Win32.DestroyWindow(overlay);if(!child.HasExited)child.Kill();SetCursorPos(old.X,old.Y);GC.KeepAlive(proc);}
 }
}
