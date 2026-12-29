using System;
using System.Linq;

namespace TouchAssistant.Services;

// Single allow-list shared by the URL bridge and the settings documentation.
internal static class BuiltinCommands
{
    internal static readonly (string Command,string Label)[] All =
    {
        ("ControlCenter","控制中心"),
        ("Touchpad","TT 触摸板"),
        ("Wheel","环形菜单"),
        ("Stage","侧边任务列表"),
        ("Overview","后台任务列表"),
        ("ArkToggle","切换快捷方舟"),
        ("BallToggle","切换触控圆点"),
        ("VirtualDial","虚拟 Dial"),
        ("Gamepad","虚拟摇杆和按钮"),
        ("AppSettings","应用设置")
    };

    internal static bool CanTransport(string? raw)=>!string.IsNullOrEmpty(raw)&&raw.Length<=256&&!raw.Any(char.IsControl); internal static bool TryGetWakeCommand(string? raw,out string command){
        command="";
        if(!CanTransport(raw)||!Uri.TryCreate(raw,UriKind.Absolute,out var uri)||uri.Scheme!="touchtoys"||
           !string.IsNullOrEmpty(uri.UserInfo)||!uri.IsDefaultPort||uri.Query.Length!=0||uri.Fragment.Length!=0)return false;
        if(uri.Host!="builtin"&&uri.Host!="command")return false;
        string path=uri.AbsolutePath;
        if(path.Length<2||path[0]!='/'||path.IndexOf('/',1)>=0||path.IndexOf('%')>=0)return false;
        command=All.FirstOrDefault(x=>string.Equals(x.Command,path.Substring(1),StringComparison.OrdinalIgnoreCase)).Command??"";
        return command.Length!=0;
    }

    internal static bool IsKnown(string command) => All.Any(x => string.Equals(x.Command,command,StringComparison.OrdinalIgnoreCase));
    internal static string UriFor(string command) => "touchtoys://builtin/"+Uri.EscapeDataString(command);
}
