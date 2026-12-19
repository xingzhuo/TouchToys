using System;
using Microsoft.Win32;

namespace TouchAssistant.Services;

internal static class StartupRegistration
{
    private const string KeyPath = @"Software\Microsoft\Windows\CurrentVersion\Run";
    private static bool Packaged {get{try{_=Windows.ApplicationModel.Package.Current.Id;return true;}catch{return false;}}}
    private static Windows.ApplicationModel.StartupTask Task()=>Windows.ApplicationModel.StartupTask.GetAsync("TouchToysStartup").AsTask().GetAwaiter().GetResult();
    public static async System.Threading.Tasks.Task SetEnabledAsync(bool value){
        using var activity=UI.Ui.EnterHostWork();if(activity==null)return;
        if(!Packaged){Enabled=value;return;}
        var task=await Windows.ApplicationModel.StartupTask.GetAsync("TouchToysStartup");
        if(UI.Ui.HostExitStarted)return;
        if(!value){task.Disable();return;}
        var state=await task.RequestEnableAsync();
        if(UI.Ui.HostExitStarted)return;
        if(state!=Windows.ApplicationModel.StartupTaskState.Enabled&&state!=Windows.ApplicationModel.StartupTaskState.EnabledByPolicy)throw new InvalidOperationException("自启动未启用，请在 Windows 设置 → 应用 → 启动中允许 TouchToys。");
    }
    internal static void MigrateLegacy(){
        if(Packaged)return;
        using var key=Registry.CurrentUser.OpenSubKey(KeyPath);
        if(key?.GetValue("TouchAssistant") is string){Enabled=true;return;}
        // Upgrade only our exact previous command, never a different installation.
        if(key?.GetValue("TouchToys") is string command&&string.Equals(command,"\""+Environment.ProcessPath+"\"",StringComparison.OrdinalIgnoreCase))Enabled=true;
    }
    public static bool Enabled
    {
        get { if(Packaged){try{return Task().State is Windows.ApplicationModel.StartupTaskState.Enabled or Windows.ApplicationModel.StartupTaskState.EnabledByPolicy;}catch{return false;}}using var key = Registry.CurrentUser.OpenSubKey(KeyPath); return (key?.GetValue("TouchToys") is string || key?.GetValue("TouchAssistant") is string); }
        set
        {
            using var key = Registry.CurrentUser.CreateSubKey(KeyPath);
            key.DeleteValue("TouchAssistant", false);
            if (value) key.SetValue("TouchToys", "\"" + Environment.ProcessPath + "\" " + Core.OriginalHostArguments.StartupFlag, RegistryValueKind.String);
            else key.DeleteValue("TouchToys", false);
        }
    }
}
