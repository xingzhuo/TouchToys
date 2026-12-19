using System;
using System.Diagnostics;
using System.Linq;
using System.Threading.Tasks;
using System.Windows.Automation;
namespace TouchAssistant.Services;
internal static class TabletPowerSettings
{
    internal static async Task Open()
    {
        SystemControl.Launch("ms-settings:powersleep");
        bool expanded=await Task.Run(async()=>{
            for(int attempt=0;attempt<16;attempt++){
                await Task.Delay(250);
                try{foreach(var process in Process.GetProcessesByName("SystemSettings"))using(process){
                    var window=AutomationElement.RootElement.FindFirst(TreeScope.Children,new PropertyCondition(AutomationElement.ProcessIdProperty,process.Id));if(window==null)continue;
                    var condition=new OrCondition(new PropertyCondition(AutomationElement.AutomationIdProperty,"SettingsGroup_PowerActions"),new PropertyCondition(AutomationElement.NameProperty,"盖子和电源按钮控件"),new PropertyCondition(AutomationElement.NameProperty,"Lid & power button controls"),new PropertyCondition(AutomationElement.NameProperty,"Lid and power button controls"));
                    var target=window.FindFirst(TreeScope.Descendants,condition);if(target==null)continue;
                    if(target.TryGetCurrentPattern(ScrollItemPattern.Pattern,out var scroll))((ScrollItemPattern)scroll).ScrollIntoView();
                    if(target.TryGetCurrentPattern(ExpandCollapsePattern.Pattern,out var expand)){((ExpandCollapsePattern)expand).Expand();return true;}
                    // Only invoke the known expander, never a power action selection.
                    if(target.TryGetCurrentPattern(InvokePattern.Pattern,out var invoke)){((InvokePattern)invoke).Invoke();return true;}
                }}catch(ElementNotAvailableException){}catch(Exception error){Diagnostics.Error(error,"TabletButtons.PowerSettings");}
            }return false;
        });
        if(!expanded)App.CurrentApp.Report(Localization.T("已打开电源设置，请展开“盖子和电源按钮控件”。"));
    }
}
