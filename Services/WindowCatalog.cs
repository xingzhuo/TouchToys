using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Linq;
using TouchAssistant.Core;
using TouchAssistant.Native;

namespace TouchAssistant.Services;

internal record RunningWindow(nint Handle, string Title, string Target, System.Collections.Generic.List<WindowTile>? Tiles=null);
internal record WindowTile(RunningWindow Window,Win32.RECT Bounds,Win32.RECT RestoreBounds);
internal static class WindowCatalog
{
    private delegate bool EnumProc(nint hwnd, nint data);
    [DllImport("user32")] private static extern bool EnumWindows(EnumProc callback, nint data);
    [DllImport("user32")] private static extern bool IsWindowVisible(nint hwnd);
    [DllImport("user32")] public static extern bool IsWindow(nint hwnd);
    [DllImport("user32")] private static extern nint GetWindow(nint hwnd, uint command);
    [DllImport("user32", CharSet = CharSet.Unicode)] private static extern int GetWindowText(nint hwnd, StringBuilder text, int count);
    private static nint GetWindowLong(nint hwnd, int index) => TouchAssistant.Native.WindowLong.Get(hwnd, index);
    [DllImport("dwmapi")] private static extern int DwmGetWindowAttribute(nint hwnd, uint attribute, out int value, int size);
    [DllImport("user32")] private static extern bool IsIconic(nint hwnd);
    [DllImport("kernel32")] private static extern nint OpenProcess(uint access, bool inherit, uint pid);
    [DllImport("kernel32")] private static extern bool CloseHandle(nint handle);

    [DllImport("kernel32", CharSet = CharSet.Unicode)] private static extern int GetApplicationUserModelId(nint process, ref uint length, StringBuilder? id);
    [DllImport("user32")] private static extern bool EnumChildWindows(nint parent, EnumProc callback, nint data);
    [DllImport("user32", SetLastError = true)] private static extern bool PostMessage(nint hwnd, uint message, nuint w, nint l);
    internal static nint SettingsHandle { get; set; }
    public static bool Minimized(nint hwnd) => IsIconic(hwnd);
    [StructLayout(LayoutKind.Sequential)] private struct Placement { public uint Length,Flags,Show; public Win32.POINT Min,Max; public Win32.RECT Normal; }
    [DllImport("user32")] private static extern bool GetWindowPlacement(nint hwnd,ref Placement placement);
    public static double Aspect(nint hwnd) { if(IsIconic(hwnd)){var placement=new Placement{Length=(uint)Marshal.SizeOf<Placement>()};if(GetWindowPlacement(hwnd,ref placement)&&placement.Normal.Height>0)return placement.Normal.Width/(double)placement.Normal.Height;}return Win32.GetWindowRect(hwnd,out var rect)&&rect.Height>0?rect.Width/(double)rect.Height:16d/9; }
    public static string TargetForWindow(nint hwnd) { Win32.GetWindowThreadProcessId(hwnd,out uint pid); if(pid==Environment.ProcessId)return ""; string target=ProcessTarget(pid);if(target.EndsWith("ApplicationFrameHost.exe",StringComparison.OrdinalIgnoreCase))EnumChildWindows(hwnd,(child,_)=>{Win32.GetWindowThreadProcessId(child,out uint childPid);if(childPid==pid)return true;string childTarget=ProcessTarget(childPid);if(!childTarget.Contains('!'))return true;target=childTarget;return false;},0);return target; }
    internal static string NormalizeTarget(string target)
    {
        target=target.Trim().Trim('"');
        const string prefix="shell:AppsFolder\\";
        if(target.StartsWith(prefix,StringComparison.OrdinalIgnoreCase))target=target[prefix.Length..];
        return target.TrimEnd('\\');
    }
    public static bool MatchesTarget(string configured,nint window)
    {
        return MatchesTarget(configured,TargetsForWindow(window));
    }
    internal static bool MatchesTarget(string configured,HashSet<string> targets)
    {
        configured=NormalizeTarget(InstalledApps.ResolveMatchTarget(configured));
        return configured.Length>0&&targets.Contains(configured);
    }
    internal static HashSet<string> TargetsForWindow(nint window)
    {
        var targets=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if(window==0||!IsWindow(window))return targets;
        Win32.GetWindowThreadProcessId(window,out uint nativePid);
        if(nativePid!=Environment.ProcessId&&WinUIBackend.TryWindowIdentity(window,out var nativeTarget,out var nativePath)){
            var t=NormalizeTarget(nativeTarget);var p=NormalizeTarget(nativePath);
            if(t.Length>0)targets.Add(t);if(p.Length>0)targets.Add(p);return targets;
        }
        var target=NormalizeTarget(TargetForWindow(window));if(target.Length>0)targets.Add(target);
        Win32.GetWindowThreadProcessId(window,out uint pid);
        nint process=OpenProcess(0x1000,false,pid);if(process==0)return targets;
        try {var path=ProcessImagePath.Read(process);if(path.Length!=0)targets.Add(NormalizeTarget(path));}
        finally {CloseHandle(process);}
        return targets;
    }
    public static bool RequestClose(nint hwnd) => IsWindow(hwnd) && PostMessage(hwnd, 0x10, 0, 0);
    private static string ProcessTarget(uint pid)
    {
        nint handle = OpenProcess(0x1000, false, pid); if (handle == 0) return "";
        try
        {
            uint length = 0;
            if (GetApplicationUserModelId(handle, ref length, null) == 122 && length is > 1 and < 4096)
            { var id = new StringBuilder((int)length); if (GetApplicationUserModelId(handle, ref length, id) == 0) return id.ToString(); }
            return ProcessImagePath.Read(handle);
        }
        finally { CloseHandle(handle); }
    }
    public static List<RunningWindow> Read()
    {
        var list = new List<RunningWindow>();
        // A window list is a single snapshot. Multiple top-level windows from
        // one process share the process identity query, not a persistent cache.
        var targets = new Dictionary<uint,string>();
        string CachedTarget(uint pid)
        {
            if(targets.TryGetValue(pid,out var value))return value;
            value=ProcessTarget(pid);
            if(value.Length!=0)targets[pid]=value;
            return value;
        }
        EnumWindows((h, _) =>
        {
            Win32.GetWindowThreadProcessId(h, out uint pid);
            if ((pid == Environment.ProcessId && h != SettingsHandle) || !IsWindowVisible(h) || GetWindow(h, 4) != 0 || ((long)GetWindowLong(h, -20) & 0x80) != 0) return true;
            if (DwmGetWindowAttribute(h, 14, out int cloaked, 4) == 0 && cloaked != 0) return true;
            var title = new StringBuilder(512); GetWindowText(h, title, title.Capacity);
            if(title.Length==0)return true;
            string caption=title.ToString();if(caption=="Program Manager")return true;
            string target = "";
            try
            {
                target = CachedTarget(pid);
                if (target.EndsWith("ApplicationFrameHost.exe", StringComparison.OrdinalIgnoreCase))
                    EnumChildWindows(h, (child, _) => { Win32.GetWindowThreadProcessId(child, out uint childPid); if (childPid == pid) return true; string childTarget = CachedTarget(childPid); if (!childTarget.Contains('!')) return true; target = childTarget; return false; }, 0);
            } catch { }
            list.Add(new(h,caption,target)); return true;
        }, 0); return list;
    }
    [DllImport("dwmapi",EntryPoint="DwmGetWindowAttribute")] private static extern int FrameBounds(nint hwnd,uint attribute,out Win32.RECT bounds,int size);
    public static List<RunningWindow> ReadStageTasks()
    {
        var all=Read();var tiles=new List<WindowTile>();
        foreach(var item in all){if(IsIconic(item.Handle))continue;if(FrameBounds(item.Handle,9,out var bounds,Marshal.SizeOf<Win32.RECT>())!=0&&!Win32.GetWindowRect(item.Handle,out bounds))continue;Win32.GetWindowRect(item.Handle,out var restore);tiles.Add(new(item,bounds,restore.Width>0?restore:bounds));}
        var grouped=new Dictionary<nint,RunningWindow>();var hidden=new HashSet<nint>();
        foreach(var monitor in tiles.GroupBy(t=>{var b=t.Bounds;var area=Win32.Monitor(new((b.Left+b.Right)/2,(b.Top+b.Bottom)/2)).rcWork;return(area.Left,area.Top,area.Right,area.Bottom);})){var members=monitor.ToList();var m=monitor.Key;var work=new TileRect(m.Left,m.Top,m.Right-m.Left,m.Bottom-m.Top);var indices=TileGrouping.Find(members.Select(t=>new TileRect(t.Bounds.Left,t.Bounds.Top,t.Bounds.Width,t.Bounds.Height)).ToArray(),work,16*Win32.Scale(new(m.Left,m.Top)));if(indices.Count<2)continue;
            var selected=indices.Select(i=>members[i]).ToList();var first=selected[0].Window;grouped[first.Handle]=new(first.Handle,$"并排任务 · {selected.Count} 个窗口",first.Target,selected);foreach(var tile in selected.Skip(1))hidden.Add(tile.Window.Handle);
        }
        return all.Where(w=>!hidden.Contains(w.Handle)).Select(w=>grouped.GetValueOrDefault(w.Handle,w)).ToList();
    }
    public static void ActivateTask(RunningWindow task,bool maximize)
    {
        if(task.Tiles is not {Count:>1}){Activate(task.Handle,maximize);return;}
        var alive=task.Tiles.Where(tile=>IsWindow(tile.Window.Handle)).ToList();
        foreach(var tile in Enumerable.Reverse(alive)){Win32.ShowWindow(tile.Window.Handle,9);var b=tile.RestoreBounds;Win32.SetWindowPos(tile.Window.Handle,0,b.Left,b.Top,b.Width,b.Height,0x14);}
        if(alive.Count>0)Activate(alive[0].Window.Handle);
    }
    public static void Activate(nint hwnd, bool maximize=false)
    {
        if (!IsWindow(hwnd)) return;
        if(maximize)Win32.ShowWindow(hwnd,3);else if (IsIconic(hwnd)) Win32.ShowWindow(hwnd, 9);
        Win32.SetForegroundWindow(hwnd);
    }
}
