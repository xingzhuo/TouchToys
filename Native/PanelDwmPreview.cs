using System;
using System.Runtime.InteropServices;

namespace TouchAssistant.Native;

// RETIRED from production task cards. Compiled only by Tests/DwmSingleHwnd as a
// historical geometry experiment; production cards use XAML snapshots only.
internal sealed class PanelDwmPreview : IDisposable
{
    internal readonly record struct Source(nint Handle,uint Thread,uint Process)
    {
        internal static Source Capture(nint handle)
        {
            uint thread=Win32.GetWindowThreadProcessId(handle,out uint pid);
            return new(handle,thread,pid);
        }
        internal bool Current=>Handle!=0&&Thread!=0&&Process!=0&&Win32.GetWindowThreadProcessId(Handle,out uint pid)==Thread&&pid==Process;
        internal bool Protected=>GetWindowDisplayAffinity(Handle,out uint affinity)&&affinity!=0;
        internal bool Available=>Current&&Win32.IsWindowVisible(Handle)&&!Protected&&
            (DwmGetWindowAttribute(Handle,14,out int cloaked,4)!=0||cloaked==0);
        internal bool DirectEligible=>Available&&Process!=(uint)Environment.ProcessId&&Win32.GetAncestor(Handle,2)==Handle&&!IsIconic(Handle);
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Properties
    {
        public uint Flags;
        public Win32.RECT Destination,Source;
        public byte Opacity;
        [MarshalAs(UnmanagedType.Bool)] public bool Visible;
        [MarshalAs(UnmanagedType.Bool)] public bool ClientOnly;
    }
    [DllImport("dwmapi")] private static extern int DwmRegisterThumbnail(nint destination,nint source,out nint thumbnail);
    [DllImport("dwmapi")] private static extern int DwmQueryThumbnailSourceSize(nint thumbnail,out Win32.SIZE sourceSize);
    [DllImport("dwmapi")] private static extern int DwmUpdateThumbnailProperties(nint thumbnail,ref Properties properties);
    [DllImport("dwmapi")] private static extern int DwmUnregisterThumbnail(nint thumbnail);
    [DllImport("dwmapi")] private static extern int DwmGetWindowAttribute(nint window,uint attribute,out int value,int bytes);
    [DllImport("user32")] private static extern bool GetWindowDisplayAffinity(nint window,out uint affinity);
    [DllImport("user32")] private static extern bool IsIconic(nint window);
    [DllImport("user32")] internal static extern bool GetClientRect(nint window,out Win32.RECT bounds);

    private nint thumbnail;
    private Win32.SIZE size;
    private Win32.RECT previousDest,previousSource;
    private byte previousAlpha;
    private bool published;
    internal bool Live=>thumbnail!=0&&published;
    internal bool ReleaseConfirmed {get;private set;}=true;
    internal int HideResult {get;private set;}
    internal int ReleaseResult {get;private set;}
    internal Source Identity {get;}
    private PanelDwmPreview(Source identity)=>Identity=identity;

    internal static PanelDwmPreview? Create(nint panel,Source source)
    {
        if(panel==0||Win32.GetWindowThreadProcessId(panel,out uint pid)==0||pid!=(uint)Environment.ProcessId||
            Win32.GetAncestor(panel,2)!=panel||!source.DirectEligible)return null;
        var result=new PanelDwmPreview(source);
        if(DwmRegisterThumbnail(panel,source.Handle,out result.thumbnail)<0||result.thumbnail==0){result.Dispose();return null;}
        if(!result.RefreshSource()){result.Dispose();return null;}
        return result;
    }
    internal bool RefreshSource()
    {
        if(thumbnail==0||!Identity.DirectEligible)return false;
        if(DwmQueryThumbnailSourceSize(thumbnail,out var next)<0||next.X<=0||next.Y<=0)return false;
        size=next;return true;
    }
    internal static Win32.RECT Intersect(Win32.RECT a,Win32.RECT b)=>new(){Left=Math.Max(a.Left,b.Left),Top=Math.Max(a.Top,b.Top),Right=Math.Min(a.Right,b.Right),Bottom=Math.Min(a.Bottom,b.Bottom)};
    internal static bool Positive(Win32.RECT r)=>r.Width>0&&r.Height>0;
    private static bool Same(Win32.RECT a,Win32.RECT b)=>a.Left==b.Left&&a.Top==b.Top&&a.Right==b.Right&&a.Bottom==b.Bottom;

    // Map a UniformToFill crop into the visible client rectangle. Scrolling
    // clips the source proportionally instead of scaling the whole picture.
    internal static bool TryCrop(Win32.RECT full,Win32.RECT viewport,Win32.SIZE source,out Win32.RECT dest,out Win32.RECT crop)
    {
        dest=Intersect(full,viewport);crop=default;
        if(!Positive(full)||!Positive(dest)||source.X<=0||source.Y<=0)return false;
        double scale=Math.Max(full.Width/(double)source.X,full.Height/(double)source.Y);
        double ox=(source.X-full.Width/scale)/2,oy=(source.Y-full.Height/scale)/2;
        int l=Math.Clamp((int)Math.Floor(ox+(dest.Left-full.Left)/scale),0,source.X-1);
        int t=Math.Clamp((int)Math.Floor(oy+(dest.Top-full.Top)/scale),0,source.Y-1);
        crop=new(){Left=l,Top=t,Right=Math.Clamp((int)Math.Ceiling(ox+(dest.Right-full.Left)/scale),l+1,source.X),
            Bottom=Math.Clamp((int)Math.Ceiling(oy+(dest.Bottom-full.Top)/scale),t+1,source.Y)};
        return true;
    }
    internal bool Update(Win32.RECT full,Win32.RECT viewport,byte opacity)
    {
        if(thumbnail==0||opacity==0||!TryCrop(full,viewport,size,out var dest,out var crop))return false;
        if(published&&Same(previousDest,dest)&&Same(previousSource,crop)&&previousAlpha==opacity)return true;
        var properties=new Properties{Flags=1|2|4|8|16,Destination=dest,Source=crop,Opacity=opacity,Visible=true,ClientOnly=false};
        if(DwmUpdateThumbnailProperties(thumbnail,ref properties)<0)return false;
        previousDest=dest;previousSource=crop;previousAlpha=opacity;published=true;return true;
    }
    // Acceptance checks compare the submitted native rectangle, source crop,
    // and alpha to the card within the same ViewChanged callback.
    internal bool MatchesPublishedGeometry(Win32.RECT full,Win32.RECT viewport,byte opacity)
        =>Live&&TryCrop(full,viewport,size,out var dest,out var crop)&&
            Same(previousDest,dest)&&Same(previousSource,crop)&&previousAlpha==opacity;
    public void Dispose()
    {
        if(thumbnail==0)return;
        var handle=thumbnail;thumbnail=0;published=false;
        // First suppress stale visuals, then release. Unconfirmed release is
        // sticky and the owning panel must hide rather than display stale data.
        var hidden=new Properties{Flags=8,Visible=false};
        HideResult=DwmUpdateThumbnailProperties(handle,ref hidden);
        ReleaseResult=DwmUnregisterThumbnail(handle);
        // DWM invalidates a relationship when its source dies. The documented
        // E_INVALIDARG for a non-existent relationship is acceptable only with
        // both independent invalid-handle results AND the original source gone.
        const int Invalid=unchecked((int)0x80070057);
        if(ReleaseResult<0&&!(ReleaseResult==Invalid&&HideResult==Invalid&&!Identity.Current)){
            ReleaseConfirmed=false;Win32.RecordGraphicsReleaseFailure();
        }
    }
}
