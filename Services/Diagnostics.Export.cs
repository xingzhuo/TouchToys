using System;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text.Json;
using TouchAssistant.Models;
namespace TouchAssistant.Services;

internal static partial class Diagnostics
{
    private static object ResourceSnapshot(){using var process=System.Diagnostics.Process.GetCurrentProcess();return new{WorkingSet=process.WorkingSet64,PrivateBytes=process.PrivateMemorySize64,PeakWorkingSet=process.PeakWorkingSet64,Handles=process.HandleCount,Threads=process.Threads.Count,CpuMilliseconds=process.TotalProcessorTime.TotalMilliseconds,UptimeSeconds=(DateTime.Now-process.StartTime).TotalSeconds};}
    public static string ExportDefault(Settings settings,string status,string description)
    {
        string folder=Path.Combine(DirectoryPath,"exports");Directory.CreateDirectory(folder);
        string path=Path.Combine(folder,$"TouchToys-diagnostics-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid().ToString("N")[..6]}.zip");
        try{Export(path,settings,status,description);Event("Diagnostics","诊断包已导出");return path;}catch{if(File.Exists(path))File.Delete(path);throw;}
    }
    public static void Export(string destination,Settings application,string status,string description,bool includeLogs=true)
    {
        var settings=application.MultiTouch;
        using var stream=File.Create(destination);using var zip=new ZipArchive(stream,ZipArchiveMode.Create);
        void Add(string name,string text){using var writer=new StreamWriter(zip.CreateEntry(name).Open());writer.Write(Redact(text));}
        var jsonOptions=new JsonSerializerOptions{WriteIndented=true};
        Add("edge-configuration.json",JsonSerializer.Serialize(new{application.ControlCenterScale,application.MultiTouch.EdgeEnabled,application.CloseGuardEnabled,Edges=application.EdgeGestures.Select((a,i)=>new{Edge=((Native.EdgeKind)i).ToString(),a.Enabled,Kind=a.Kind.ToString(),BuiltIn=a.Kind==ActionKind.BuiltIn?a.Command:null})},jsonOptions));
        string[] recent;long total;lock(gate){recent=edgeEvents.ToArray();total=edgeTotal;}
        Add("edge-events.log",string.Join("\n",recent));
        Add("environment.json",JsonSerializer.Serialize(new{BuildId=typeof(Diagnostics).Assembly.ManifestModule.ModuleVersionId,Session=Environment.ProcessId,OS=Environment.OSVersion.Version.ToString(),Revision=Microsoft.Win32.Registry.GetValue(@"HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows NT\CurrentVersion","UBR",null),Displays=System.Windows.Forms.Screen.AllScreens.Select(s=>new{s.Primary,Bounds=new{s.Bounds.X,s.Bounds.Y,s.Bounds.Width,s.Bounds.Height},Work=new{s.WorkingArea.X,s.WorkingArea.Y,s.WorkingArea.Width,s.WorkingArea.Height},Scale=Native.Win32.Scale(new(s.Bounds.X+s.Bounds.Width/2,s.Bounds.Y+s.Bounds.Height/2))})},jsonOptions));
        Add("diagnostic-report.txt",$"边缘手势诊断 v2\n构建标识：{typeof(Diagnostics).Assembly.ManifestModule.ModuleVersionId}\n当前状态（不是历史状态）：{status}\n本次进程累计事件：{total}；保留最近 {recent.Length} 条，较早记录可能已覆盖。\n测试前请重启应用，关闭设置窗口后分别从顶部左右角、左侧中部滑入三次，再立即导出。\n请在问题描述注明每次测试时间、边缘、是否旋转及结果。\nedge-events.log：Start 是接收到触点，Finish 包含取消/排除/位移，Top 是识别结果，Side 是侧边输入，Recovery 是恢复等待。\n缺少事件不直接证明驱动故障，应结合边缘配置、窗口状态和接管注册日志。\n仅记录边缘距离和状态，不记录完整轨迹、窗口标题或键盘输入。\n");
        Add("application.json",JsonSerializer.Serialize(new{application.SchemaVersion,application.BallEnabled,application.BallSize,application.Opacity,application.ArkEnabled,application.ArkSize,application.ArkOpacity,application.CloseGuardEnabled,application.UseSystemAccent,Dial=new{application.Dial.Size,application.Dial.Opacity,application.Dial.CenterToolHint,Tools=application.Dial.Tools.Select(t=>new{t.Preset,Clockwise=t.Clockwise.Kind.ToString(),CounterClockwise=t.CounterClockwise.Kind.ToString()})},ArkProfiles=application.ArkProfiles.Count,Launchers=application.Launchers.Count,Edges=application.EdgeGestures.Select(a=>a.Kind.ToString()),BallBindings=application.Gestures.Select(a=>a.Kind.ToString()),Resources=ResourceSnapshot(),ManagedMemory=GC.GetTotalMemory(false)},new JsonSerializerOptions{WriteIndented=true}));
        Add("summary.json",JsonSerializer.Serialize(new{Version=typeof(Diagnostics).Assembly.GetName().Version?.ToString(),OS=RuntimeInformation.OSDescription,OSArchitecture=RuntimeInformation.OSArchitecture.ToString(),ProcessArchitecture=RuntimeInformation.ProcessArchitecture.ToString(),ExportedAt=DateTimeOffset.Now,Status=status,settings.Enabled,settings.EdgeEnabled,settings.MaxSpacing,settings.HoldSeconds,Bindings=settings.Bindings.Select(b=>new{b.Fingers,b.Gesture,TemplatePoints=b.Points.Count}),Description=description},new JsonSerializerOptions{WriteIndented=true}));
        if(includeLogs)lock(gate){foreach(var name in new[]{"application.log","application.log.previous","errors.log","errors.log.previous","touch-relay.log","touch-relay.log.previous","native-input.json","native-touchpad.json"}){var path=Path.Combine(DirectoryPath,name);if(File.Exists(path))Add(name,File.ReadAllText(path));}
            var legacy=Path.Combine(SettingsStore.DirectoryPath,"errors.log");if(File.Exists(legacy)){using var file=File.OpenRead(legacy);if(file.Length>MaxBytes)file.Seek(-MaxBytes,SeekOrigin.End);using var reader=new StreamReader(file);Add("legacy-errors.log",reader.ReadToEnd());}}
        if(includeLogs){
            var route=Path.Combine(DirectoryPath,"supervisor-route.log");
            try{
                if(File.Exists(route)){
                    using var file=new FileStream(route,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete);
                    long end=file.Length&~1L,start=Math.Max(0,end-MaxBytes);
                    file.Position=start;
                    var bytes=new byte[(int)(end-start)];
                    int read=0,chunk;while(read<bytes.Length&&(chunk=file.Read(bytes,read,bytes.Length-read))>0)read+=chunk;
                    // Native Core and the bridge append UTF-16 LE without a BOM.
                    var lines=System.Text.Encoding.Unicode.GetString(bytes,0,read&~1).TrimStart('\uFEFF');
                    if(start>0){int firstLine=lines.IndexOf('\n');lines=firstLine>=0?lines[(firstLine+1)..]:"";}
                    Add("supervisor-route.log",lines);
                }
            }catch(IOException){Add("supervisor-route-status.txt","Supervisor route log was not readable during export.");}
             catch(UnauthorizedAccessException){Add("supervisor-route-status.txt","Supervisor route log was not accessible during export.");}
        }
        Add("README.txt","诊断包由用户主动导出，不会自动上传。请先检查内容后作为附件反馈。包含应用各模块的配置概况、运行事件、版本、系统、手势种类、错误堆栈和最近转发帧的数量/标记/时序。包含屏幕几何信息、触点起始边缘距离及结束位移；不含屏幕截图、完整触摸轨迹、绘制模板、按键绑定或启动目标。旧异常消息可能包含第三方程序信息，请检查后再分享。\n1460 = ERROR_TIMEOUT（操作超时），仅凭错误码不能判断驱动或应用的具体原因。");
    }
}
