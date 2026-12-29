using System;
using System.Threading;
using Microsoft.Win32;

namespace TouchAssistant.Services;

internal static class StartupRegistration
{
    private const string KeyPath = @"Software\Microsoft\Windows\CurrentVersion\Run";
    private const string StartupTaskId="TouchToysStartup";
    private static readonly SemaphoreSlim Requests=new(1,1);
    private static bool Packaged {get{try{_=Windows.ApplicationModel.Package.Current.Id;return true;}catch{return false;}}}
    private static bool IsEnabled(Windows.ApplicationModel.StartupTaskState state)=>
        state is Windows.ApplicationModel.StartupTaskState.Enabled or Windows.ApplicationModel.StartupTaskState.EnabledByPolicy;
    private static Windows.ApplicationModel.StartupTask Task()=>Windows.ApplicationModel.StartupTask.GetAsync(StartupTaskId).AsTask().GetAwaiter().GetResult();
    public static async System.Threading.Tasks.Task SetEnabledAsync(bool value){
        using var activity=UI.Ui.EnterHostWork();if(activity==null)return;
        await Requests.WaitAsync();
        try{
            if(UI.Ui.HostExitStarted)return;
            if(!Packaged){SetLegacyEnabled(value);return;}
            var task=await Windows.ApplicationModel.StartupTask.GetAsync(StartupTaskId);
            if(UI.Ui.HostExitStarted||IsEnabled(task.State)==value)return;
            if(value)await task.RequestEnableAsync();
            else task.Disable();
            if(UI.Ui.HostExitStarted)return;
            var actual=await Windows.ApplicationModel.StartupTask.GetAsync(StartupTaskId);
            if(UI.Ui.HostExitStarted)return;
            if(IsEnabled(actual.State)!=value)throw new InvalidOperationException(value?
                "自启动未启用，请在 Windows 设置 → 应用 → 启动中允许 TouchToys。":
                "Windows 未允许关闭自启动，请检查系统启动应用设置或设备策略。");
        }finally{Requests.Release();}
    }
    internal static void MigrateLegacy(){
        if(Packaged)return;
        using var key=Registry.CurrentUser.OpenSubKey(KeyPath);
        if(key?.GetValue("TouchAssistant") is string){SetLegacyEnabled(true);return;}
        // Upgrade only our exact previous command, never a different installation.
        if(key?.GetValue("TouchToys") is string command&&string.Equals(command,"\""+Environment.ProcessPath+"\"",StringComparison.OrdinalIgnoreCase))SetLegacyEnabled(true);
    }
    public static bool Enabled
    {
        get { if(Packaged){try{return IsEnabled(Task().State);}catch{return false;}}using var key = Registry.CurrentUser.OpenSubKey(KeyPath); return (key?.GetValue("TouchToys") is string || key?.GetValue("TouchAssistant") is string); }
    }
    private static void SetLegacyEnabled(bool value)
    {
        // The packaged app never writes Run; its startup task is OS-owned.
        if(Packaged)throw new InvalidOperationException("Packaged startup requires StartupTask.");
        using var key = Registry.CurrentUser.CreateSubKey(KeyPath);
        key.DeleteValue("TouchAssistant", false);
        if (value) key.SetValue("TouchToys", "\"" + Environment.ProcessPath + "\" " + Core.OriginalHostArguments.StartupFlag, RegistryValueKind.String);
        else key.DeleteValue("TouchToys", false);
    }
}
