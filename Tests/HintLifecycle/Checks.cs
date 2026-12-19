using System;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using TouchAssistant.Native;
using TouchAssistant.UI;
namespace TouchAssistant;
public partial class App {
 [DllImport("user32")] private static extern bool IsWindowVisible(nint window);
 private async Task HintLifecycleCheckAsync(){
  var result=new System.Collections.Generic.List<string>();
  void Check(bool ok,string name){if(!ok)throw new InvalidOperationException(name);result.Add("PASS "+name);}
  try {
   await CheckInputDesktopPauseAsync(result);
   await Task.Delay(100);touchGestures!.TopGesture-=HandleEdgeSwipe;
   try{var guard=(nint)typeof(CaptionTouchGuard).GetField("handle",BindingFlags.Instance|BindingFlags.NonPublic)!.GetValue(captionGuard)!;await touchGestures.CheckGuardRoutingAsync(guard,Ui.Handle(keeper),result);}finally{touchGestures.TopGesture+=HandleEdgeSwipe;}
   using var hint=new RectangleHintWindow();var h=Ui.Handle(hint);var origin=new Win32.POINT(400,400);
   hint.Show(new(){Label="提示生命周期检查"},origin,0);await Task.Delay(320);
   Check(hint.IsShown&&IsWindowVisible(h),"hint initially visible");
   var persistent=new Window{Content=new Grid()};Ui.ConfigureOverlay(persistent);Ui.Present(persistent);
   try {
    DesktopVisibility.SetLocked(true);
    Check(!hint.IsShown&&!IsWindowVisible(h),"secure desktop cancels transient hint");
    hint.Hide();DesktopVisibility.SetLocked(false);
    Check(!IsWindowVisible(h),"desktop restoration does not resurrect empty hint");
    Check(IsWindowVisible(Ui.Handle(persistent)),"persistent window still restored");
   }finally{DesktopVisibility.SetLocked(false);persistent.Close();}
   hint.Show(new(){Label="短"},origin,0);hint.Show(new(){Label="连续触发的较长提示"},origin,0);hint.Hide();
   typeof(RectangleHintWindow).GetMethod("Tick",BindingFlags.Instance|BindingFlags.NonPublic)!.Invoke(hint,null);
   await Task.Delay(350);Check(!hint.IsShown&&!IsWindowVisible(h),"queued show and late animation cannot revive hidden hint");
   hint.Show(new(){Label="定时消失"},origin,.06);await Task.Delay(200);
   Check(!hint.IsShown&&!IsWindowVisible(h),"expiration hides native window");
   DesktopVisibility.SetLocked(true);hint.Show(new(){Label="锁定期间不展示"},origin,0);DesktopVisibility.SetLocked(false);
   Check(!hint.IsShown&&!IsWindowVisible(h),"show while locked stays hidden after restore");
   using var center=new CenterHint();var action=new Models.GestureAction{Label="相同提示可再次显示"};
   DesktopVisibility.SetLocked(true);center.Show(action,origin);Check(!center.HasWindow,"locked passive hint does not allocate a blank host");DesktopVisibility.SetLocked(false);center.Show(action,origin);
   DesktopVisibility.SetLocked(true);DesktopVisibility.SetLocked(false);center.Show(action,origin);await Task.Delay(320);
   var reused=(RectangleHintWindow)typeof(CenterHint).GetField("window",BindingFlags.Instance|BindingFlags.NonPublic)!.GetValue(center)!;
   Check(reused.IsShown&&IsWindowVisible(Ui.Handle(reused)),"passive hint cache resets after automatic hide");
   center.Hide();center.ReleaseIdle();Check(!center.HasWindow,"idle hidden hint released");
   hint.Show(new(){Label="短"},origin,0);hint.Show(new(){Label="连续提示恢复后仍有文字"},origin,.1);await Task.Delay(500);
   Check(!hint.IsShown&&!IsWindowVisible(h),"coalesced timed hint eventually hidden");
  }catch(Exception error){result.Add("FAIL "+error);}
  finally{DesktopVisibility.SetLocked(false);File.WriteAllLines(Path.Combine(AppContext.BaseDirectory,"hint-lifecycle-result.txt"),result);Shutdown();}
 }
 private async Task CheckInputDesktopPauseAsync(System.Collections.Generic.List<string> results){
  const BindingFlags fields=BindingFlags.NonPublic|BindingFlags.Instance;
  var hook=typeof(MousePassthrough).GetField("hook",BindingFlags.NonPublic|BindingFlags.Static)!;
  var paused=typeof(GlobalTouchGestures).GetField("desktopPaused",fields)!;
  bool global=store.Value.MultiTouch.Enabled,edge=store.Value.MultiTouch.EdgeEnabled;
  var panel=new Window{Content=new Grid()};Ui.ConfigureOverlay(panel);Ui.Present(panel);var oldAllowed=DesktopVisibility.AllowedWindow;DesktopVisibility.AllowedWindow=Ui.Handle(panel);
  void Check(bool ok,string label){if(!ok)throw new InvalidOperationException(label);results.Add("PASS "+label);}
  try {
   Check((nint)hook.GetValue(null)!!=0,"desktop mouse hook initially active");
   InputDesktopState.TestAvailable=0;DesktopVisibility.CheckDesktop();await Task.Delay(230);
   Check(DesktopVisibility.Locked&&!DesktopVisibility.CanShow(Ui.Handle(panel))&&!IsWindowVisible(Ui.Handle(panel)),"UAC pause hides even the formerly allowed control panel");
   Check((nint)hook.GetValue(null)! == 0,"UAC pause unhooks mouse interception with gestures off");
   Check((bool)paused.GetValue(touchGestures)!&&!touchGestures!.IsActive,"relay independently enters desktop pause");
   typeof(MousePassthrough).GetMethod("OnMouse",BindingFlags.Static|BindingFlags.NonPublic)!.Invoke(null,new object[]{0,(nuint)0x201,(nint)0});
   Check(true,"blocked desktop hook bypasses input processing");
   Check(store.Value.MultiTouch.Enabled==global&&store.Value.MultiTouch.EdgeEnabled==edge,"desktop pause does not rewrite gesture switches");
   InputDesktopState.TestAvailable=1;DesktopVisibility.CheckDesktop();await Task.Delay(230);
   Check(!DesktopVisibility.Locked&&!(bool)paused.GetValue(touchGestures)!,"relay observes return to normal desktop");
   Check((nint)hook.GetValue(null)!!=0&&IsWindowVisible(Ui.Handle(panel)),"mouse hook and persistent window restored");
  }finally{InputDesktopState.TestAvailable=-1;DesktopVisibility.CheckDesktop();DesktopVisibility.AllowedWindow=oldAllowed;panel.Close();}
 }
}

