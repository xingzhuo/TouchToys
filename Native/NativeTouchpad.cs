using System;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Automation;
using System.Runtime.InteropServices;
using TouchAssistant.Services;
namespace TouchAssistant.Native;
internal static class NativeTouchpad
{
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern int GetWindowText(nint hwnd,StringBuilder text,int count);
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern nint FindWindow(string name,string? title);
    private static SystemInputControl.Candidate? observed;
    private static bool launching;
    private static int discoveryGeneration;
    internal static void CancelDiscovery()=>discoveryGeneration++;
    internal static bool CanAdjust(SystemInputControl.Candidate c)=>!Core.InputSurfacePolicy.IsSharedRoot(c.Parent,c.Class);
    internal static void Remember(SystemInputControl.Candidate candidate){if(CanAdjust(candidate))observed=candidate;}
    internal static bool IsSurface(SystemInputControl.Candidate c)
    {
        if(!CanAdjust(c))return false;
        var text=new StringBuilder(256);GetWindowText((nint)c.Handle,text,text.Capacity);
        string name=text.ToString();
        return (observed is {} saved&&saved.Handle==c.Handle&&saved.Pid==c.Pid&&saved.Started==c.Started&&Math.Abs(saved.Rect.Width-c.Rect.Width)<=32&&Math.Abs(saved.Rect.Height-c.Rect.Height)<=32)||c.Class.Contains("Touchpad",StringComparison.OrdinalIgnoreCase)||IsPadName(name);
    }
    private static bool IsPadName(string name)=>name.Equals("Virtual touchpad",StringComparison.OrdinalIgnoreCase)||name.Equals("Touchpad",StringComparison.OrdinalIgnoreCase)||name=="虚拟触摸板"||name=="触摸板";
    // Invoke the system-owned toggle. Never hide or close the shared TextInputHost HWND.
    private static bool ToggleTaskbar(CancellationToken token)
    {
        var hwnd=FindWindow("Shell_TrayWnd",null);if(hwnd==0)return false;
        var root=AutomationElement.FromHandle(hwnd);
        var condition=new OrCondition(new PropertyCondition(AutomationElement.NameProperty,"Virtual touchpad"),new PropertyCondition(AutomationElement.NameProperty,"Touchpad"),new PropertyCondition(AutomationElement.NameProperty,"虚拟触摸板"),new PropertyCondition(AutomationElement.NameProperty,"触摸板"));
        var button=root.FindFirst(TreeScope.Descendants,condition);
        if(button==null||!button.Current.IsEnabled)return false;
        if(button.TryGetCurrentPattern(TogglePattern.Pattern,out var toggle)){token.ThrowIfCancellationRequested();((TogglePattern)toggle).Toggle();return true;}
        if(button.TryGetCurrentPattern(InvokePattern.Pattern,out var invoke)){token.ThrowIfCancellationRequested();((InvokePattern)invoke).Invoke();return true;}
        return false;
    }
    public static async void Toggle()
    {
        if(launching)return;launching=true;int generation=++discoveryGeneration;
        try{
            using var timeout=new CancellationTokenSource(1500);
            var query=Task.Run(()=>ToggleTaskbar(timeout.Token));
            if(await Task.WhenAny(query,Task.Delay(1500))!=query){
                App.CurrentApp.Report("系统触摸板暂未响应，请稍后重试。");
                // Keep the single-flight gate while the provider completes; never queue repeated invocations.
                try{await query;}catch(OperationCanceledException){}return;
            }
            bool toggled=await query;
            if(generation!=discoveryGeneration)return;
            if(!toggled){
                SystemControl.Launch("ms-virtualtouchpad:");
                App.CurrentApp.Report("已请求打开触摸板；如需切换开关，请在系统任务栏设置中显示“虚拟触摸板”按钮。");
            }
            Diagnostics.Event("Touchpad.Toggle",toggled?"System taskbar toggle":"System activation URI; no host HWND mutation");
        }catch(OperationCanceledException){App.CurrentApp.Report("系统触摸板响应超时，请稍后重试。");}
        catch(Exception error){Diagnostics.Error(error,"Touchpad.Toggle");App.CurrentApp.Report("触摸板未响应，请尝试系统任务栏上的触摸板按钮。");}
        finally{launching=false;}
    }
    private static async Task ObserveOpened(System.Collections.Generic.List<SystemInputControl.Candidate> before,int generation)
    {
        for(int i=0;i<4;i++){
            await Task.Delay(250);if(generation!=discoveryGeneration)return;
            var added=SystemInputControl.Discover().Where(c=>CanAdjust(c)&&c.Visible&&c.Rect.Width>=160&&c.Rect.Height>=100&&!before.Any(b=>b.Handle==c.Handle&&b.Started==c.Started&&b.Visible&&b.Rect==c.Rect)).ToList();
            var leaves=added.Where(c=>!added.Any(child=>child.Parent==c.Handle)).ToList();
            if(leaves.Count==1&&App.CurrentApp.KeyboardTarget?.Handle!=leaves[0].Handle){Remember(leaves[0]);App.CurrentApp.TouchpadControl.ScheduleAutoApply();return;}
        }
        App.CurrentApp.TouchpadControl.ScheduleAutoApply();
    }
}
