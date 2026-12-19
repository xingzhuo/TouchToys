using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using System.Windows.Automation;
using TouchAssistant.Services;

namespace TouchAssistant.Native;

// Opt-in experiments on a user-identified native input surface. No injection or input interception.
internal sealed class SystemInputControl : IDisposable
{
    internal record Bounds(int X,int Y,int Width,int Height);
    internal record Candidate(long Handle,long Parent,int Pid,long Started,string Path,string Class,bool Visible,Bounds Rect,long Style,long ExStyle,uint Dpi,Bounds? Dwm,string Integrity)
    {
        public string Title => "[omitted: may contain input]";
        public override string ToString()=>$"{System.IO.Path.GetFileName(Path)} · {Class} · {Rect.Width}×{Rect.Height} · 0x{Handle:X}";
    }
    internal record Backup(Candidate Target,uint Color,byte Alpha,uint Flags,bool Opacity,bool Position,long Marker);
    private const string MarkerName="TouchAssistant.NativeInput.Identity";
    private readonly string journal;
    private readonly List<object> events=new();
    private List<Candidate> baseline=new();
    private bool baselineTaken,disposed,busy;
    private static readonly Core.AsyncWorkLifetime activities=new();
    private static int releaseFault;
    private System.Threading.CancellationTokenSource? probeCancel;
    private bool CanPublish=>!disposed&&!observationClosing&&!activities.Closed;
    private static void MarkReleaseFault()=>System.Threading.Interlocked.Exchange(ref releaseFault,1);
    internal static void BeginHostExit(){activities.Close();foreach(var owner in owners.ToArray()){try{owner.Dispose();}catch(Exception error){MarkReleaseFault();Diagnostics.Error(error,"NativeInput.Exit");}}}
    internal static async Task<bool> ConfirmHostExitAsync(){BeginHostExit();try{await activities.Close().WaitAsync(TimeSpan.FromSeconds(3));}catch(TimeoutException){return false;}return owners.Count==0&&System.Threading.Volatile.Read(ref releaseFault)==0;}
    private int experimentGeneration;
    private readonly object mutationGate=new();
    private Backup? backup;
    private Candidate? selectedTarget;
    private Candidate? target{
        get=>selectedTarget;
        set{selectedTarget=value;RefreshObservation();}
    }
    private static readonly List<SystemInputControl> owners=new();
    private bool Available(Candidate c)=>!owners.Any(o=>o!=this&&o.target is {} t&&(t.Handle==c.Handle||t.Handle==c.Parent||t.Parent==c.Handle));
    private nint hook;
    private uint hookPid;
    private bool geometryQueued,observationClosing;
    private readonly EventCallback callback;
    private readonly Microsoft.UI.Dispatching.DispatcherQueue dispatcher;
    private readonly OverlayTimer geometryCheck;

    internal string RecoveryPath=>journal;
    public Candidate? Target=>target;
    public bool OpacityVerified {get;private set;}

    public bool OpacityPassed {get;private set;}

    public bool Busy=>busy;
    public void ResetControl()
    {
        if(!CanPublish)return;
        Restore();RestoreSaved(Path.GetDirectoryName(journal)!,Path.GetFileName(journal));
        target=null;baselineTaken=false;OpacityPassed=false;
        if(File.Exists(journal+".stop"))File.Delete(journal+".stop");
        SetStatus("已恢复原始透明度。再次打开输入面板时可自动识别并应用。");
    }
    public string Status {get;private set;}="打开系统触摸键盘后自动应用；也可在“识别与恢复”中手动选择。";
    public string Layout {get;set;}="默认键盘";
    public event Action? Changed;
    public SystemInputControl(string directory,bool touchpad=false)
    {
        if(touchpad)Status="打开系统触摸板后尝试自动应用；识别不准确时可手动选择窗口。";owners.Add(this);Layout=touchpad?"系统触摸板":"默认键盘";journal=Path.Combine(directory,touchpad?"touchpad-restore.json":"native-input-restore.json");dispatcher=Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread();callback=OnEvent;
        geometryCheck=new OverlayTimer(dispatcher);geometryCheck.IsRepeating=false;geometryCheck.Interval=TimeSpan.FromMilliseconds(250);geometryCheck.Tick+=(_,_)=>CheckGeometry();
        // No global observer until automatic opacity or a selected target needs it.
    }
    private static readonly JsonSerializerOptions Json=new(){WriteIndented=true};
    private void Note(string operation,object detail){if(events.Count>=120)events.RemoveAt(0);events.Add(new{At=DateTimeOffset.Now,Operation=operation,Detail=detail});WriteReport();}
    private void SetStatus(string value){if(!CanPublish||Status==value)return;Status=value;Changed?.Invoke();}
    public string WriteReport()
    {
        string text=JsonSerializer.Serialize(new{OS=RuntimeInformation.OSDescription,Architecture=RuntimeInformation.ProcessArchitecture.ToString(),Layout,Status,BaselineTaken=baselineTaken,Baseline=baseline,Target=target,OpacityPassed,OpacityVerified,Events=events},Json);
        Directory.CreateDirectory(Diagnostics.DirectoryPath);string path=Path.Combine(Diagnostics.DirectoryPath,Layout=="系统触摸板"?"native-touchpad.json":"native-input.json");File.WriteAllText(path,Diagnostics.Redact(text));return path;
    }
    public void ClearTarget(){RequireIdle();Restore();target=null;OpacityPassed=false;SetStatus("布局已切换，请重新记录隐藏状态并扫描。");baselineTaken=false;}
    public void Baseline(){RequireIdle();Restore();if(File.Exists(journal+".stop"))File.Delete(journal+".stop");target=null;baseline=Discover();baselineTaken=true;Note("HiddenSnapshot",baseline);SetStatus("已记录隐藏状态。请打开系统触摸键盘或触摸板，然后扫描。 ");}
    public List<Candidate> Scan()
    {
        RequireIdle();Restore();target=null;var all=Discover();Note("VisibleSnapshot",all);
        bool ChangedWindow(Candidate c)=>!baseline.Any(b=>Same(c,b)&&b.Visible&&b.Rect==c.Rect);
        var candidates=all.Where(c=>(Layout!="系统触摸板"||NativeTouchpad.CanAdjust(c))&&c.Visible&&c.Rect.Width>80&&c.Rect.Height>40).OrderByDescending(ChangedWindow).ToList();
        SetStatus(!baselineTaken?"请先隐藏面板并点击第 1 步记录，再打开面板扫描。":candidates.Count==0?"未发现可访问的系统输入窗口。请打开原生键盘后重新扫描；能力诊断报告会记录当前构建信息。":!candidates.Any(ChangedWindow)?"输入宿主的窗口尺寸未变化，已列出仍可访问的候选。请选择实际键盘对应的窗口测试透明度；全屏宿主不代表可移动的键盘面板。":"变化的窗口排在前面。请选择与实际键盘／触摸板一致的窗口，再执行实验。");return candidates;
    }
    public async Task DiagnoseAsync()
    {
        RequireIdle();Scan();var activity=activities.Enter()??throw new ObjectDisposedException(nameof(SystemInputControl));busy=true;
        var query=Task.Run(()=>Discover().Where(c=>c.Visible).Take(4).Select(c=>{try{return (object)new{c.Handle,Elements=Uia(c)};}catch(Exception e){return new{c.Handle,Error=e.Message};}}).ToArray());
        try{if(await Task.WhenAny(query,Task.Delay(3000))==query){if(!CanPublish){await query;return;}Note("ReadOnlyCapabilities",await query);SetStatus("只读能力报告已保存；这不代表已识别键盘或通过输入验证。");}
            else if(CanPublish){Note("ReadOnlyCapabilities","UIA timeout; no target modified");SetStatus("UI Automation 超时；窗口快照已保存，未修改原生面板。");}}
        finally{if(query.IsCompleted){busy=false;activity.Dispose();if(CanPublish)Changed?.Invoke();}else _=FinishDiagnosisAsync(query,activity);}
    }
    private async Task FinishDiagnosisAsync(Task query,IDisposable activity){try{await query;}catch(Exception error){Diagnostics.Error(error,"NativeInput.Diagnose");}finally{busy=false;activity.Dispose();if(CanPublish)Changed?.Invoke();}}
    public Task SelectAsync(Candidate value)
    {
        RequireIdle();if(Layout=="系统触摸板"&&!NativeTouchpad.CanAdjust(value))throw new InvalidOperationException("这是共享输入宿主，不能作为独立触摸板调整透明度。当前系统未暴露可调整的触摸板窗口。");if(!Available(value))throw new InvalidOperationException("此窗口已用于另一个输入面板，请选择独立的键盘或触摸板窗口。");Restore();if(!Valid(value))throw new InvalidOperationException("Input window identity changed.");target=value;baselineTaken=true;OpacityPassed=OpacityVerified=false;
        if(File.Exists(journal+".stop"))File.Delete(journal+".stop");
        if(!Valid(value))throw new InvalidOperationException("输入面板已重建，请刷新列表。");
        SetStatus("已识别输入面板，可直接调整透明度。");return Task.CompletedTask;
    }
    private TouchAssistant.Models.SettingsStore? settings;
    private bool AutoApply=>settings!=null&&(Layout=="系统触摸板"?settings.Value.AutoTouchpadOpacity:settings.Value.AutoNativeInputOpacity);
    public void BindSettings(TouchAssistant.Models.SettingsStore value){settings=value;try{ResetControl();ScheduleAutoApply();}catch(Exception error){Diagnostics.Error(error,"NativeInput.StartupRestore");SetStatus("原始透明度恢复失败："+error.Message);}}
    private bool NeedsAutoObservation=>AutoApply&&
        (Layout=="\u7cfb\u7edf\u89e6\u6478\u677f"?settings!.Value.TouchpadOpacity:settings!.Value.TouchKeyboardOpacity)<100;
    // All calls on the owning UI thread. A selected target still needs
    // hide/destroy observation even with auto-apply disabled.
    private void RefreshObservation(){
        bool auto=!disposed&&!observationClosing&&NeedsAutoObservation;
        uint? desired=auto?0u:!disposed&&!observationClosing&&selectedTarget is {} c?(uint)c.Pid:null;
        // The outer window may be hosted in another process. Preserve the
        // original parent hide/destroy checks rather than narrowing unsafely.
        if(desired is uint pid&&pid!=0&&selectedTarget is {} selected&&selected.Parent!=0){
            Win32.GetWindowThreadProcessId((nint)selected.Parent,out uint parentPid);
            if(parentPid!=pid)desired=0u;
        }
        if(hook!=0&&desired.HasValue&&hookPid==desired.Value)return;
        if(hook!=0){
            if(!UnhookWinEvent(hook))throw new InvalidOperationException("System input event release not confirmed.");
            hook=0;hookPid=0;
        }
        if(!desired.HasValue)return;
        // SHOW through LOCATIONCHANGE includes only the existing relevant
        // window-event range; skip events from this application.
        hook=SetWinEventHook(0x8001,0x800B,0,callback,desired.Value,0,2);
        if(hook==0)throw new InvalidOperationException("System input window observation unavailable.");
        hookPid=desired.Value;
    }
    public void ScheduleAutoApply(){
        if(!CanPublish)return;
        RefreshObservation();geometryCheck.Stop();
        if(NeedsAutoObservation)geometryCheck.Start();
    }
    private void QueueGeometry(){
        if(!CanPublish||geometryQueued||!NeedsAutoObservation)return;
        geometryQueued=true;
        if(!dispatcher.TryEnqueue(()=>{
            geometryQueued=false;
            try{ScheduleAutoApply();}catch(Exception error){Diagnostics.Error(error,"NativeInput.Observer");SetStatus(error.Message);}
        }))geometryQueued=false;
    }
    public async Task<List<Candidate>> RefreshOpacityTarget()
    {
        RequireIdle();
        if(Layout=="系统触摸板"&&target is {} previous){var now=Inspect((nint)previous.Handle,previous.Parent);if(now!=null&&(Math.Abs(now.Rect.Width-previous.Rect.Width)>64||Math.Abs(now.Rect.Height-previous.Rect.Height)>64)){Restore();target=null;SetStatus("输入宿主尺寸已变化，已恢复透明度并等待重新识别触摸板。");return new();}}
        var options=Discover().Where(c=>Available(c)&&(Layout!="系统触摸板"||NativeTouchpad.CanAdjust(c))&&c.Visible&&c.Rect.Width>=160&&c.Rect.Height>=100).ToList();
        var saved=(Layout=="系统触摸板"?settings?.Value.TouchpadOpacityTarget:settings?.Value.NativeInputOpacityTarget)??"";
        var matches=options.Where(c=>Signature(c)==saved&&(Layout=="系统触摸板"?NativeTouchpad.IsSurface(c):!NativeTouchpad.IsSurface(c))).ToList();
        Candidate? chosen=matches.Count==1?matches[0]:null;
        if(chosen==null&&Layout=="系统触摸板"){var pads=options.Where(NativeTouchpad.IsSurface).ToList();if(pads.Count==1)chosen=pads[0];}
        if(chosen==null&&Layout!="系统触摸板"){
            var keyboard=options.Where(c=>IsKeyboardSurface(c)&&!NativeTouchpad.IsSurface(c)).OrderByDescending(c=>(long)c.Rect.Width*c.Rect.Height).ToList();
            if(keyboard.Count==1)chosen=keyboard[0];
        }
        if(chosen!=null&&Layout=="系统触摸板"&&chosen.Parent!=0){
            // Alpha belongs on a matching outer surface, never a fullscreen/shared host.
            var surface=chosen;var roots=options.Where(c=>c.Parent==0&&c.Pid==surface.Pid&&Math.Abs(c.Rect.X-surface.Rect.X)<=16&&Math.Abs(c.Rect.Y-surface.Rect.Y)<=16&&Math.Abs(c.Rect.Width-surface.Rect.Width)<=32&&Math.Abs(c.Rect.Height-surface.Rect.Height)<=32).ToList();
            if(roots.Count==1)chosen=roots[0];
        }
        if(chosen!=null){
            if(target==null||!Same(chosen,target)){await SelectAsync(chosen);}
            if(settings==null||AutoApply)ApplyOpacity((Layout=="系统触摸板"?settings?.Value.TouchpadOpacity:settings?.Value.TouchKeyboardOpacity)??100);
        }else SetStatus(Layout=="系统触摸板"?"未识别到独立触摸板窗口；本系统可能不支持触摸板透明度。键盘设置不受影响。":options.Count==0?"等待打开系统输入面板…":"发现多个输入窗口，请在下方选择一次（通常选第一个即可）；以后自动识别同类面板。");
        return options;
    }
    internal static string Signature(Candidate c)=>System.IO.Path.GetFileName(c.Path)+"|"+c.Class+"|"+(c.Parent!=0?"child":"root");
    private static bool IsKeyboardSurface(Candidate c)
    {
        double scale=Math.Max(1,c.Dpi/96d);var area=Win32.Monitor(new(c.Rect.X,c.Rect.Y)).rcMonitor;
        return c.Parent!=0&&c.Rect.Width>=300*scale&&c.Rect.Height>=180*scale&&c.Rect.Height<area.Height*.9&&c.Rect.Width>c.Rect.Height*1.3;
    }
    public void ApplyOpacity(int percent)
    {
        RequireIdle();RefreshObservation();if(target==null){SetStatus("已保存，打开所选输入面板后自动应用。");return;}
        if(!Valid(target)||!Win32.IsWindowVisible((nint)target.Handle)){Restore();target=null;SetStatus("已保存，等待输入面板重新显示。");return;}
        if(percent>=100){Restore();SetStatus("当前不透明度 100%");return;}
        if(Layout=="系统触摸板"&&!NativeTouchpad.CanAdjust(target)){Restore();target=null;SetStatus("共享输入宿主不支持独立触摸板透明度，已恢复。");return;}
        Alpha(percent);OpacityPassed=true;SetStatus($"已请求不透明度 {Math.Clamp(percent,40,100)}%，请以实际显示效果为准。");
    }
    private static object Uia(Candidate c)
    {
        var element=AutomationElement.FromHandle((nint)c.Handle);var rows=new List<object>();
        void Add(AutomationElement e){var v=e.Current;bool? move=null;try{if(e.TryGetCurrentPattern(TransformPattern.Pattern,out var p))move=((TransformPattern)p).Current.CanMove;}catch{}rows.Add(new{v.ClassName,ControlType=v.ControlType.ProgrammaticName,v.IsOffscreen,Bounds=v.BoundingRectangle.ToString(),CanMove=move});}
        Add(element);var child=TreeWalker.ControlViewWalker.GetFirstChild(element);for(int n=0;child!=null&&n<24;n++){Add(child);child=TreeWalker.ControlViewWalker.GetNextSibling(child);}return rows;
    }
    private void RequireIdle(){if(!CanPublish)throw new ObjectDisposedException(nameof(SystemInputControl));if(busy)throw new InvalidOperationException("请等待当前实验结束。");}
    private Candidate RequireTarget(){if(!CanPublish||DesktopVisibility.Locked||!InputDesktopState.CanInteract())throw new InvalidOperationException("Input desktop unavailable.");var c=target??throw new InvalidOperationException("请先选择目标窗口。");if(Layout=="系统触摸板"&&!NativeTouchpad.CanAdjust(c))throw new InvalidOperationException("共享输入宿主不支持独立触摸板透明度。");if(File.Exists(journal+".stop"))throw new InvalidOperationException("已执行恢复命令，请重新记录隐藏状态。");if(!baselineTaken)throw new InvalidOperationException("请先记录隐藏状态。");if(!Valid(c)||!Win32.IsWindowVisible((nint)c.Handle)||(backup!=null&&GetProp((nint)c.Handle,MarkerName)!=(nint)backup.Marker))throw new InvalidOperationException("目标已隐藏或重建，请重新扫描。");return c;}
    private void SaveBackup(bool opacity,bool position)
    {
        var c=RequireTarget();RefreshObservation();if(hook==0)throw new InvalidOperationException("Input window restoration observer unavailable.");if(backup!=null){backup=backup with{Opacity=backup.Opacity||opacity,Position=backup.Position||position};Persist();return;}
        if(File.Exists(journal))throw new InvalidOperationException("发现上次修改的恢复记录，请先点击恢复原始透明度和位置。");
        c=c with{Rect=Rect((nint)c.Handle),ExStyle=Style((nint)c.Handle,-20)};
        uint color=0,flags=0;byte alpha=255;
        if((c.ExStyle&0x80000)!=0&&!GetLayeredWindowAttributes((nint)c.Handle,out color,out alpha,out flags))throw new InvalidOperationException("当前构建不支持安全恢复此分层窗口，已停止修改。");
        long marker=Random.Shared.NextInt64(1,long.MaxValue);Error(SetProp((nint)c.Handle,MarkerName,(nint)marker),"SetProp identity");
        backup=new(c,color,alpha,flags,opacity,position,marker);Persist();
    }
    private void Persist(){Directory.CreateDirectory(Path.GetDirectoryName(journal)!);File.WriteAllText(journal,JsonSerializer.Serialize(backup,Json));}
    private static void Error(bool ok,string operation){if(!ok)throw new Win32Exception(Marshal.GetLastWin32Error(),operation);}
    private static long Style(nint h,int index){Marshal.SetLastPInvokeError(0);var value=GetWindowLongPtr(h,index);int error=Marshal.GetLastPInvokeError();if(value==0&&error!=0)throw new Win32Exception(error);return value.ToInt64();}
    private static void Style(nint h,long value){Marshal.SetLastPInvokeError(0);var old=SetWindowLongPtr(h,-20,(nint)value);int error=Marshal.GetLastPInvokeError();if(old==0&&error!=0)throw new Win32Exception(error);}
    private void Alpha(int percent)
    {
        var c=RequireTarget();var h=(nint)c.Handle;byte alpha=(byte)Math.Round(Math.Clamp(percent,40,100)*2.55);
        if(backup!=null&&GetLayeredWindowAttributes(h,out _,out byte current,out uint flags)&&(flags&2)!=0&&current==alpha)return;
        SaveBackup(true,false);Style(h,Style(h,-20)|0x80000);
        Error(SetLayeredWindowAttributes(h,backup!.Color,alpha,backup.Flags|2),"SetLayeredWindowAttributes");
        Error(GetLayeredWindowAttributes(h,out _,out byte actual,out _),"GetLayeredWindowAttributes");if(actual!=alpha)throw new InvalidOperationException("透明度读回不一致。");Note("OpacityAPI",new{Percent=percent,Readback=actual,Result="API_ONLY; visual/input unverified"});
    }
    public async Task ProbeOpacity()
    {
        RequireIdle();RequireTarget();Restore();using var activity=activities.Enter()??throw new ObjectDisposedException(nameof(SystemInputControl));using var cancellation=new System.Threading.CancellationTokenSource();probeCancel=cancellation;OpacityPassed=false;busy=true;int generation=experimentGeneration;
        try{foreach(int value in new[]{100,80,60,40}){if(!CanPublish||generation!=experimentGeneration)throw new OperationCanceledException("实验已恢复或取消。");SetStatus($"透明度实验 {value}%：请检查视觉、输入与候选词，随后自动恢复。");Alpha(value);await Task.Delay(2500,cancellation.Token);}OpacityPassed=CanPublish&&generation==experimentGeneration;}
        catch(OperationCanceledException) when(cancellation.IsCancellationRequested||!CanPublish||generation!=experimentGeneration){}
        catch(Exception e){if(CanPublish&&generation==experimentGeneration){Note("OpacityFailed",new{e.Message,e.HResult});SetStatus("当前构建不支持透明度实验："+e.Message);}}
        finally{if(ReferenceEquals(probeCancel,cancellation))probeCancel=null;bool passed=OpacityPassed;try{if(CanPublish&&generation==experimentGeneration){Restore();OpacityPassed=passed;if(passed)SetStatus("透明度接口实验已恢复；仅在实际外观和输入均正常时勾选确认。");}}finally{busy=false;if(CanPublish)Changed?.Invoke();}}
    }
    public void ConfirmOpacity(bool value){if(!CanPublish)return;OpacityVerified=value&&OpacityPassed;if(!OpacityVerified)Restore();Changed?.Invoke();}
    public void SetOpacity(int percent){RequireIdle();if(!OpacityVerified)throw new InvalidOperationException("尚未确认视觉和输入。");try{Alpha(percent);}catch{Restore();OpacityPassed=false;throw;}}
    private static Bounds Rect(nint h){Error(Win32.GetWindowRect(h,out var r),"GetWindowRect");return new(r.Left,r.Top,r.Width,r.Height);}
    private static void Place(Candidate c,int x,int y)
    {
        int px=x,py=y;if(c.Parent!=0){var p=new Win32.POINT(x,y);Error(ScreenToClient((nint)c.Parent,ref p),"ScreenToClient");px=p.X;py=p.Y;}
        Error(SetWindowPos((nint)c.Handle,0,px,py,0,0,0x15),"SetWindowPos");
    }
    public void Restore()
    {
        lock(mutationGate){
        experimentGeneration++;probeCancel?.Cancel();
        geometryCheck.Stop();
        OpacityVerified=false;if(backup==null){RefreshObservation();return;}var value=backup;backup=null;
        try{string result=RestoreBackup(value);if(File.Exists(journal))File.Delete(journal);Note("Restore",result);}
        catch(Exception e){backup=value;Note("RestoreFailed",new{e.Message,e.HResult});throw;}
        RefreshObservation();
        }
    }
    private static string RestoreBackup(Backup b)
    {
        if(!Valid(b.Target)){if(!Win32.IsWindow((nint)b.Target.Handle))return "SKIPPED: original window no longer exists";throw new InvalidOperationException("Original input window identity is unconfirmed; restore journal retained.");}
        if(GetProp((nint)b.Target.Handle,MarkerName)!=(nint)b.Marker)throw new InvalidOperationException("恢复记录与窗口标记不一致，已保留恢复记录，未修改其它窗口。");var h=(nint)b.Target.Handle;
        if(b.Opacity){if((b.Target.ExStyle&0x80000)!=0){Style(h,Style(h,-20)|0x80000);Error(SetLayeredWindowAttributes(h,b.Color,b.Alpha,b.Flags),"Restore opacity");}else Style(h,Style(h,-20)&~0x80000L);}
        if(b.Position)Place(b.Target,b.Target.Rect.X,b.Target.Rect.Y);
        // Successful setters are not release evidence. Verify the original
        // identity and every owned external value before deleting its journal.
        if(!Valid(b.Target))throw new InvalidOperationException("Input window identity changed during restoration.");
        if(b.Opacity){
            if((Style(h,-20)&0x80000)!=(b.Target.ExStyle&0x80000))throw new InvalidOperationException("Restored layered style mismatch.");
            if((b.Target.ExStyle&0x80000)!=0){
                Error(GetLayeredWindowAttributes(h,out uint color,out byte alpha,out uint flags),"Restore opacity readback");
                if(flags!=b.Flags||((flags&1)!=0&&color!=b.Color)||((flags&2)!=0&&alpha!=b.Alpha))throw new InvalidOperationException("Restored opacity readback mismatch.");
            }
        }
        if(b.Position){var restored=Rect(h);if(restored.X!=b.Target.Rect.X||restored.Y!=b.Target.Rect.Y)throw new InvalidOperationException("Restored input position mismatch.");}
        if(RemoveProp(h,MarkerName)!=(nint)b.Marker||GetProp(h,MarkerName)!=0)throw new InvalidOperationException("Input restore marker removal unconfirmed.");
        return "RESTORED: original alpha/style/position read back";
    }
    internal static bool RecoverPendingExit(string directory,string filename){
        var path=Path.Combine(directory,filename);
        if(!File.Exists(path))return true;
        if((File.GetAttributes(path)&(FileAttributes.ReparsePoint|FileAttributes.Directory))!=0)return false;
        var saved=JsonSerializer.Deserialize<Backup>(File.ReadAllText(path));
        if(saved==null)return false;
        // Reuse the existing exact window identity and restore readback.
        RestoreBackup(saved);
        File.Delete(path);
        return !File.Exists(path);
    }
    public static void RestoreSaved(string directory,string filename="native-input-restore.json"){Directory.CreateDirectory(directory);var path=Path.Combine(directory,filename);File.WriteAllText(path+".stop","restore requested");if(!File.Exists(path))return;var b=JsonSerializer.Deserialize<Backup>(File.ReadAllText(path));if(b!=null)RestoreBackup(b);File.Delete(path);}
    private void OnEvent(nint h,uint ev,nint hwnd,int obj,int child,uint tid,uint time)
    {
        if(disposed||observationClosing||h!=hook||obj!=0||child!=0)return;
        if(ev==0x8002&&NeedsAutoObservation){var name=new StringBuilder(80);GetClassName(hwnd,name,name.Capacity);if(name.ToString() is "Windows.UI.Core.CoreWindow" or "IPTip_Main_Window")QueueGeometry();}
        if(target==null||(hwnd!=(nint)target.Handle&&hwnd!=(nint)target.Parent))return;
        if(ev==0x800B)QueueGeometry();
        if(ev is 0x8001 or 0x8003){var observed=target;dispatcher.TryEnqueue(()=>{if(disposed||observationClosing||!ReferenceEquals(target,observed))return;try{Restore();target=null;OpacityPassed=false;SetStatus("等待输入面板重新显示，届时自动应用已保存的透明度。");}catch(Exception e){SetStatus("恢复失败："+e.Message);}});}
    }
    private async void CheckGeometry()
    {
        if(!CanPublish||busy||!NeedsAutoObservation||DesktopVisibility.Locked)return;
        try{await RefreshOpacityTarget();}catch(Exception error){Diagnostics.Error(error,"NativeInput.AutoOpacity");SetStatus("透明度暂未应用："+error.Message);}
    }
    public void Dispose(){
        if(disposed)return;
        observationClosing=true;geometryCheck.Dispose();
        // Restore before releasing the observer. If release fails, retain the
        // delegate via owners and allow retry instead of losing the hook.
        try{Restore();}
        catch(Exception error){MarkReleaseFault();Diagnostics.Error(error,"NativeInput.Restore");throw;}
        try{RefreshObservation();}catch{MarkReleaseFault();throw;}
        if(backup!=null||File.Exists(journal)){MarkReleaseFault();throw new InvalidOperationException("Input restoration journal remains.");}
        disposed=true;owners.Remove(this);Changed=null;settings=null;selectedTarget=null;
    }
    private static bool Same(Candidate a,Candidate b)=>a.Handle==b.Handle&&a.Pid==b.Pid&&a.Started==b.Started&&a.Class==b.Class&&a.Path==b.Path;
    internal static void CheckOwnedWindow(nint hwnd)
    {
        Win32.GetWindowThreadProcessId(hwnd,out uint pid);if(pid!=Environment.ProcessId)throw new InvalidOperationException("测试只能操作本进程窗口。");
        long original=Style(hwnd,-20);uint color=0,flags=0;byte alpha=255;bool layered=(original&0x80000)!=0;
        if(layered)Error(GetLayeredWindowAttributes(hwnd,out color,out alpha,out flags),"Read fixture alpha");
        var rect=Rect(hwnd);var c=new Candidate(hwnd.ToInt64(),0,(int)pid,0,"fixture","fixture",true,rect,0,original,96,null,"fixture");
        try{Style(hwnd,original|0x80000);Error(SetLayeredWindowAttributes(hwnd,0,204,2),"Fixture alpha");Error(GetLayeredWindowAttributes(hwnd,out _,out byte read,out _),"Fixture readback");if(read!=204)throw new InvalidOperationException("透明度读回失败。");}
        finally{if(layered)Error(SetLayeredWindowAttributes(hwnd,color,alpha,flags),"Restore fixture alpha");Style(hwnd,original);}
        if(Style(hwnd,-20)!=original||Rect(hwnd)!=rect)throw new InvalidOperationException("窗口未恢复。");
    }
    private static bool Valid(Candidate c){try{return Inspect((nint)c.Handle,c.Parent) is {} now&&Same(c,now);}catch{return false;}}
    public static List<Candidate> Discover()
    {
        var inputPids=new HashSet<uint>();
        foreach(string name in new[]{"TextInputHost","TabTip","InputApp","WindowsInternal.ComposableShell.Experiences.TextInput.InputApp"})
            foreach(var process in Process.GetProcessesByName(name)){using(process)inputPids.Add((uint)process.Id);}
        var result=new List<Candidate>();
        void Add(nint h,long parent){Win32.GetWindowThreadProcessId(h,out uint pid);if(inputPids.Contains(pid)&&Inspect(h,parent) is {} c)result.Add(c);}
        // Input children may be hosted by a top-level window owned by another process.
        EnumWindows((h,_)=>{Add(h,0);EnumChildWindows(h,(child,_)=>{if(result.Count<512)Add(child,GetParent(child));return result.Count<512;},0);return result.Count<512;},0);return result;
    }
    private static Candidate? Inspect(nint h,long parent)
    {
        Win32.GetWindowThreadProcessId(h,out uint pid);if(pid==0)return null;
        nint process=OpenProcess(0x1000,false,pid);if(process==0)return null;
        try{var image=new StringBuilder(32768);uint length=(uint)image.Capacity;if(!QueryFullProcessImageName(process,0,image,ref length)||!GetProcessTimes(process,out long created,out _,out _,out _))return null;string path=image.ToString();string file=Path.GetFileName(path);
            if(!new[]{"TextInputHost.exe","TabTip.exe","InputApp.exe","WindowsInternal.ComposableShell.Experiences.TextInput.InputApp.exe"}.Contains(file,StringComparer.OrdinalIgnoreCase))return null;
            if(!path.StartsWith(Environment.GetFolderPath(Environment.SpecialFolder.Windows)+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)&&!path.StartsWith(Environment.GetFolderPath(Environment.SpecialFolder.CommonProgramFiles)+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))return null;
            var cls=new StringBuilder(256);GetClassName(h,cls,cls.Capacity);var rect=Rect(h);Bounds? dwm=null;if(DwmGetWindowAttribute(h,9,out var bounds,Marshal.SizeOf<Win32.RECT>())==0)dwm=new(bounds.Left,bounds.Top,bounds.Width,bounds.Height);
            return new(h.ToInt64(),parent,(int)pid,DateTime.FromFileTimeUtc(created).Ticks,path,cls.ToString(),Win32.IsWindowVisible(h),rect,Style(h,-16),Style(h,-20),Win32.GetDpiForWindow(h),dwm,Integrity(process));
        }catch{return null;}finally{if(!CloseHandle(process))MarkReleaseFault();}
    }
    private static string Integrity(nint process)
    {
        if(!OpenProcessToken(process,8,out var token))return "unavailable:"+Marshal.GetLastWin32Error();
        try{GetTokenInformation(token,25,0,0,out uint size);if(size==0)return "unavailable";var data=Marshal.AllocHGlobal((int)size);try{if(!GetTokenInformation(token,25,data,size,out _))return "unavailable";var sid=Marshal.ReadIntPtr(data);byte count=Marshal.ReadByte(GetSidSubAuthorityCount(sid));return Marshal.ReadInt32(GetSidSubAuthority(sid,(uint)(count-1))).ToString("X");}finally{Marshal.FreeHGlobal(data);}}finally{if(!CloseHandle(token))MarkReleaseFault();}
    }
    [DllImport("user32",CharSet=CharSet.Unicode,SetLastError=true)]private static extern bool SetProp(nint h,string name,nint value);
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern nint GetProp(nint h,string name);
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern nint RemoveProp(nint h,string name);
    [DllImport("user32")]private static extern nint GetParent(nint h);
    private delegate bool EnumCallback(nint hwnd,nint param);
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)]private struct MonitorInfo{public int Size;public Win32.RECT Monitor,Work;public uint Flags;[MarshalAs(UnmanagedType.ByValTStr,SizeConst=32)]public string Device;}
    [DllImport("user32",EntryPoint="GetMonitorInfoW",CharSet=CharSet.Unicode,SetLastError=true)]private static extern bool GetMonitorInfoEx(nint h,ref MonitorInfo info);
    private delegate void EventCallback(nint hook,uint ev,nint hwnd,int obj,int child,uint tid,uint time);
    [DllImport("user32")]private static extern bool EnumWindows(EnumCallback callback,nint param);
    [DllImport("user32")]private static extern bool EnumChildWindows(nint parent,EnumCallback callback,nint param);
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern int GetClassName(nint h,StringBuilder value,int max);
    private static nint GetWindowLongPtr(nint h,int index) => TouchAssistant.Native.WindowLong.Get(h, index);
    private static nint SetWindowLongPtr(nint h,int index,nint value) => TouchAssistant.Native.WindowLong.Set(h, index, value);
    [DllImport("user32",SetLastError=true)]private static extern bool SetLayeredWindowAttributes(nint h,uint color,byte alpha,uint flags);
    [DllImport("user32",SetLastError=true)]private static extern bool GetLayeredWindowAttributes(nint h,out uint color,out byte alpha,out uint flags);
    [DllImport("user32",SetLastError=true)]private static extern bool SetWindowPos(nint h,nint after,int x,int y,int width,int height,uint flags);
    [DllImport("user32",SetLastError=true)]private static extern bool ScreenToClient(nint h,ref Win32.POINT p);
    [DllImport("user32")]private static extern nint SetWinEventHook(uint min,uint max,nint module,EventCallback callback,uint pid,uint tid,uint flags);
    [DllImport("user32")]private static extern bool UnhookWinEvent(nint hook);
    [DllImport("dwmapi")]private static extern int DwmGetWindowAttribute(nint h,int attr,out Win32.RECT rect,int size);
    [DllImport("advapi32",SetLastError=true)]private static extern bool OpenProcessToken(nint p,uint access,out nint token);
    [DllImport("advapi32",SetLastError=true)]private static extern bool GetTokenInformation(nint token,int kind,nint data,uint length,out uint needed);
    [DllImport("advapi32")]private static extern nint GetSidSubAuthorityCount(nint sid);
    [DllImport("advapi32")]private static extern nint GetSidSubAuthority(nint sid,uint index);
    [DllImport("kernel32")]private static extern bool CloseHandle(nint h);
    [DllImport("kernel32",SetLastError=true)]private static extern nint OpenProcess(uint access,bool inherit,uint pid);
    [DllImport("kernel32",CharSet=CharSet.Unicode,SetLastError=true)]private static extern bool QueryFullProcessImageName(nint process,uint flags,StringBuilder path,ref uint size);
    [DllImport("kernel32",SetLastError=true)]private static extern bool GetProcessTimes(nint process,out long creation,out long exit,out long kernel,out long user);
}
