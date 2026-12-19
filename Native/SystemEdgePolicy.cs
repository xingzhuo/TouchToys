using System;
using System.IO;
using Microsoft.Win32;
using TouchAssistant.Models;
using TouchAssistant.Services;
namespace TouchAssistant.Native;

// Migration only: new edge recognition never writes Windows EdgeUI policies.
internal sealed class SystemEdgePolicy : IDisposable
{
    private readonly SideEdgeSettings sideSettings;
    private bool migrationFault;
    private const string Key=@"Software\Policies\Microsoft\Windows\EdgeUI";
    public static string Status {get;private set;}="未修改系统边缘手势策略";
    public SystemEdgePolicy(SettingsStore settings,bool restoreOnly=false)
    {
        sideSettings=new SideEdgeSettings(settings,restoreOnly);
        string journal=Path.Combine(SettingsStore.DirectoryPath,"edge-policy-restore.txt");
        if(!File.Exists(journal))return;
        try{
            string previous=File.ReadAllText(journal);
            using(var read=Registry.CurrentUser.OpenSubKey(Key)){if(read?.GetValue("AllowEdgeSwipe") is not int current||current!=0){File.Delete(journal);return;}}
            if(previous!="absent"&&!int.TryParse(previous,out _))throw new InvalidDataException("旧边缘策略恢复记录无效，已保留记录。");
            using var key=Registry.CurrentUser.OpenSubKey(Key,true)??throw new InvalidOperationException("旧边缘策略路径不可写。");
            if(previous=="absent")key.DeleteValue("AllowEdgeSwipe",false);else key.SetValue("AllowEdgeSwipe",int.Parse(previous),RegistryValueKind.DWord);
            if(!Equals(key.GetValue("AllowEdgeSwipe"),previous=="absent"?null:(object)int.Parse(previous)))throw new IOException("Edge policy restore readback failed");
            File.Delete(journal);Status="已恢复旧版本修改的边缘策略，系统可能需要重新登录。";Diagnostics.Event("EdgePolicy",Status);
        }catch(Exception error) when(error is UnauthorizedAccessException or System.Security.SecurityException){
            migrationFault=true;
            Status="旧版本边缘策略因系统权限限制尚未恢复；记录已保留，可在有权限时恢复。当前边缘手势不依赖该策略。";
            Diagnostics.State("EdgePolicy",Status);
        }catch(Exception error){migrationFault=true;Status="旧版本的边缘策略尚未恢复，恢复记录已保留："+error.Message;Diagnostics.Error(error,"EdgePolicy.Migration");}
    }
    internal bool StopForHostExit()=>sideSettings.StopForHostExit()&&!migrationFault&&!File.Exists(Path.Combine(SettingsStore.DirectoryPath,"edge-policy-restore.txt"));
    public void Dispose()=>StopForHostExit();
}
