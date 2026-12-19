using System.Runtime.InteropServices;
using TouchAssistant.Native;
using TouchAssistant.Models;
internal sealed class Fixture:Form {
 public int Closes;
 protected override void WndProc(ref Message m){if(m.Msg==0x112&&((long)m.WParam&0xfff0)==0xf060){Closes++;return;}base.WndProc(ref m);}
}
internal static class Program {
 [DllImport("user32")] static extern bool SetCursorPos(int x,int y);
 [DllImport("user32")] static extern bool SetForegroundWindow(nint h);
 [DllImport("user32")] static extern bool AttachThreadInput(uint first,uint second,bool attach);
 [DllImport("kernel32")] static extern uint GetCurrentThreadId();
 [DllImport("user32")] static extern nint WindowFromPoint(Win32.POINT p);
 [DllImport("user32")] static extern nint SendMessage(nint h,uint m,nuint w,nint l);
 [DllImport("user32")] static extern nint SetMessageExtraInfo(nint extra);
 [DllImport("user32")] static extern bool IsWindowVisible(nint h);
 [DllImport("user32",CharSet=CharSet.Unicode)] static extern nint FindWindow(string cls,string title);
 static int checks;
 static void Check(bool value,string label){if(!value)throw new Exception(label);Console.WriteLine("PASS "+label);checks++;}
 static void Pump(){var end=DateTime.UtcNow.AddMilliseconds(350);while(DateTime.UtcNow<end){Application.DoEvents();Thread.Sleep(5);}}
 [STAThread] static int Main(string[] args){
  Application.SetHighDpiMode(HighDpiMode.PerMonitorV2);if(args.Contains("--style-ownership"))return StyleOwnershipChecks.Run();if(args.Contains("--input-release"))return InputReleaseChecks.Run();if(args.Contains("--layered-frame"))return LayeredFrameChecks.Run();if(args.Contains("--process-image-path"))return ProcessImagePathChecks.Run();if(args.Contains("--panel-shadow"))return PanelShadowChecks.Run();if(args.Contains("--foreground-subscriptions"))return ForegroundChecks.Run();if(args.Contains("--scaling"))return ScalingChecks.Run();if(args.Contains("--probe"))return Probe.Run();Win32.GetCursorPos(out var oldCursor);var oldForeground=Win32.GetForegroundWindow();
  try {
   using var fixture=new Fixture{Text="TouchToys isolated close-guard check",WindowState=FormWindowState.Maximized};fixture.Show();var foregroundThread=Win32.GetWindowThreadProcessId(Win32.GetForegroundWindow(),out _);var currentThread=GetCurrentThreadId();bool attached=foregroundThread!=currentThread&&AttachThreadInput(currentThread,foregroundThread,true);try{SetForegroundWindow(fixture.Handle);}finally{if(attached)AttachThreadInput(currentThread,foregroundThread,false);}Pump();Check(Win32.GetForegroundWindow()==fixture.Handle,"isolated fixture is foreground");
   Check(CaptionTouchGuard.TryCloseBounds(fixture.Handle,out var rect),"native close bounds recognized");
   var store=new SettingsStore();using var guard=new CaptionTouchGuard(store);Pump();
   var overlay=(nint)typeof(CaptionTouchGuard).GetField("handle",System.Reflection.BindingFlags.Instance|System.Reflection.BindingFlags.NonPublic)!.GetValue(guard)!;
   var point=new Win32.POINT((rect.Left+rect.Right)/2,(rect.Top+rect.Bottom)/2);SetCursorPos(point.X,point.Y);
   Win32.GetWindowRect(overlay,out var actual);Console.WriteLine($"overlay={overlay:X} hit={WindowFromPoint(point):X} foreground={Win32.GetForegroundWindow():X} fixture={fixture.Handle:X} visible={IsWindowVisible(overlay)} bounds={actual.Left},{actual.Top},{actual.Right},{actual.Bottom} expected={rect.Left},{rect.Top},{rect.Right},{rect.Bottom}");Check(overlay!=0&&WindowFromPoint(point)==overlay,"overlay covers close button");
   Check(WindowFromPoint(new(rect.Left-10,point.Y))!=overlay,"maximize area not covered");
   SendMessage(overlay,0x201,1,0);Win32.GetCursorPos(out var cursor);Console.WriteLine($"pressed={typeof(CaptionTouchGuard).GetField("pressedTarget",System.Reflection.BindingFlags.Instance|System.Reflection.BindingFlags.NonPublic)!.GetValue(guard)} cursor={cursor.X},{cursor.Y} recheck={CaptionTouchGuard.TryCloseBounds(fixture.Handle,out _)}");SendMessage(overlay,0x202,0,0);Pump();Console.WriteLine($"closes={fixture.Closes}");Check(fixture.Closes==1,"mouse close reaches normal system command");
   var extra=SetMessageExtraInfo(unchecked((nint)0xff515700L));try{SendMessage(overlay,0x201,1,0);SendMessage(overlay,0x202,0,0);}finally{SetMessageExtraInfo(extra);}Pump();Check(fixture.Closes==1,"touch-promoted mouse does not close");
   SendMessage(overlay,0x201,1,0);SetCursorPos(rect.Left-20,rect.Bottom+20);SendMessage(overlay,0x202,0,0);Pump();Check(fixture.Closes==1,"drag outside cancels close");
   SetCursorPos(point.X,point.Y);Pump();
   var clicks=new[]{new Win32.INPUT{type=0,data=new Win32.INPUTUNION{mi=new Win32.MOUSEINPUT{dwFlags=2}}},new Win32.INPUT{type=0,data=new Win32.INPUTUNION{mi=new Win32.MOUSEINPUT{dwFlags=4}}}};
   Check(Win32.SendInput(2,clicks,Marshal.SizeOf<Win32.INPUT>())==2,"mouse input injected into isolated fixture");Pump();Check(fixture.Closes==2,"desktop mouse click reaches close command");
   store.Value.CloseGuardEnabled=false;store.Notify();Check(!IsWindowVisible(overlay),"disabled guard hidden");
   fixture.WindowState=FormWindowState.Normal;Pump();Check(!CaptionTouchGuard.TryCloseBounds(fixture.Handle,out _),"restored window unguarded");
   Check(!CaptionTouchGuard.TryCloseBounds(0,out _),"invalid target rejected");
   Console.WriteLine($"{checks} checks passed");return 0;
  }catch(Exception e){Console.Error.WriteLine(e);return 1;}finally{SetCursorPos(oldCursor.X,oldCursor.Y);SetForegroundWindow(oldForeground);}
 }
}







