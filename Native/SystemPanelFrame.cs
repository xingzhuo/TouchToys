using System;
using System.Runtime.InteropServices;
using Microsoft.UI.Xaml;

namespace TouchAssistant.Native;

// Remove the non-client inset; control-center custom corners also disable DWM's fill.
// Other panels retain their existing native frame policy.
internal static class SystemPanelFrame
{
    private delegate nint Subclass(nint h,uint msg,nuint wp,nint lp,nuint id,nuint data);
    private static readonly Subclass callback=Procedure;
    private static readonly Subclass contentCallback=ContentProcedure;
    [DllImport("comctl32")] private static extern bool SetWindowSubclass(nint h,Subclass proc,nuint id,nuint data);
    [DllImport("comctl32")] private static extern bool RemoveWindowSubclass(nint h,Subclass proc,nuint id);
    [DllImport("comctl32")] private static extern nint DefSubclassProc(nint h,uint msg,nuint wp,nint lp);
    [DllImport("dwmapi")] private static extern int DwmSetWindowAttribute(nint h,uint attribute,ref uint value,uint size);
    private static nint GetStyle(nint h,int index) => TouchAssistant.Native.WindowLong.Get(h, index);
    private static nint SetStyle(nint h,int index,nint value) => TouchAssistant.Native.WindowLong.Set(h, index, value);
    private delegate bool EnumCallback(nint h,nint p);
    [DllImport("user32")]private static extern bool EnumChildWindows(nint h,EnumCallback callback,nint p);
    [DllImport("user32")]private static extern nint GetParent(nint h);
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern int GetClassName(nint h,System.Text.StringBuilder name,int count);
    [DllImport("user32")]private static extern bool GetClientRect(nint h,out Win32.RECT r);
    [StructLayout(LayoutKind.Sequential)]private struct WindowPosition{public nint Window,After;public int X,Y,Width,Height;public uint Flags;}
    internal static string Children(nint h){var text=new System.Text.StringBuilder();Win32.GetWindowRect(h,out var r);EnumChildWindows(h,(child,_)=>{var name=new System.Text.StringBuilder(256);GetClassName(child,name,256);Win32.GetWindowRect(child,out var c);text.AppendLine($"{name}: {c.Left-r.Left},{c.Top-r.Top},{c.Width},{c.Height}; parent={GetParent(child)==h}");return true;},0);return text.ToString();}
    [DllImport("gdi32.dll")]private static extern nint CreateRoundRectRgn(int left,int top,int right,int bottom,int width,int height);
    private static bool DeleteObject(nint value)=>Win32.DeleteObject(value);
    [DllImport("user32.dll")]private static extern int SetWindowRgn(nint window,nint region,bool redraw);
    private static readonly System.Collections.Generic.Dictionary<nint,double> radii=new();
    [DllImport("user32")]private static extern int GetWindowRgn(nint window,nint region);
    [DllImport("gdi32")]private static extern bool PtInRegion(nint region,int x,int y);
    internal static string RegionDiagnostics(nint handle){var r=CreateRoundRectRgn(0,0,1,1,0,0);try{return $"Region={GetWindowRgn(handle,r)}; CornerInside={PtInRegion(r,0,0)}; Requested={(radii.TryGetValue(handle,out var requested)?requested:0)}";}finally{DeleteObject(r);}}
    [DllImport("user32")]private static extern int FillRect(nint dc,ref Win32.RECT rect,nint brush);
    [DllImport("gdi32")]private static extern nint GetStockObject(int index);
    private static bool applyingRadius;
    private static readonly System.Collections.Generic.Dictionary<nint,(int Width,int Height,double Radius)> appliedRadii=new();
    internal static void SetCornerRadius(nint handle,int width,int height,double radius){
        radii[handle]=radius;if(applyingRadius)return;if(appliedRadii.TryGetValue(handle,out var applied)&&applied==(width,height,radius))return;applyingRadius=true;try{
        uint square=1;DwmSetWindowAttribute(handle,33,ref square,4);DwmSetWindowAttribute(handle,2,ref square,4);
        int diameter=(int)Math.Round(Math.Clamp(radius,0,Math.Min(width,height)/2d)*2);
        // Leave one physical pixel around the composition curve for its antialiased edge.
        int pad=radius>0?1:0;var region=CreateRoundRectRgn(-pad,-pad,width+1+pad,height+1+pad,diameter+2*pad,diameter+2*pad);
        if(region!=0){appliedRadii[handle]=(width,height,radius);if(SetWindowRgn(handle,region,true)==0){appliedRadii.Remove(handle);DeleteObject(region);}}
        EnumChildWindows(handle,(child,_)=>{if(GetParent(child)!=handle)return true;var name=new System.Text.StringBuilder(128);GetClassName(child,name,128);if(name.ToString()!="Microsoft.UI.Content.DesktopChildSiteBridge")return true;var childRegion=CreateRoundRectRgn(-pad,-pad,width+1+pad,height+1+pad,diameter+2*pad,diameter+2*pad);if(childRegion!=0&&SetWindowRgn(child,childRegion,true)==0)DeleteObject(childRegion);return true;},0);
        }finally{applyingRadius=false;}
    }
    public static void Attach(Window window)
    {
        nint handle=WinRT.Interop.WindowNative.GetWindowHandle(window);
        // SetBorderAndTitleBar can retain WS_THICKFRAME: DWM paints its top row
        // even with COLOR_NONE. Remove the sizing style, retain native DWM shadow.
        SetStyle(handle,-16,(nint)(GetStyle(handle,-16).ToInt64()&~0x00c40000L));
        SetWindowSubclass(handle,callback,404,0);
        window.Closed+=(_,_)=>{radii.Remove(handle);appliedRadii.Remove(handle);RemoveWindowSubclass(handle,callback,404);};
        Win32.SetWindowPos(handle,0,0,0,0,0,0x37);
        FitContent(handle);
        window.DispatcherQueue.TryEnqueue(()=>FitContent(handle));
    }
    // WinUI retains a one-pixel top inset in its content bridge even after the
    // non-client area is removed. Fill that row with the same acrylic surface;
    // leave the top-level window and its DWM shadow/corners intact.
    private static void FitContent(nint h)
    {
        if(!GetClientRect(h,out var client))return;
        EnumChildWindows(h,(child,_)=>{
            if(GetParent(child)!=h)return true;var name=new System.Text.StringBuilder(128);GetClassName(child,name,128);
            if(name.ToString()!="Microsoft.UI.Content.DesktopChildSiteBridge")return true;
            SetWindowSubclass(child,contentCallback,405,0);
            Win32.SetWindowPos(child,0,0,0,client.Width,client.Height,0x14);return false;
        },0);
    }
    private static nint ContentProcedure(nint h,uint msg,nuint wp,nint lp,nuint id,nuint data)
    {
        if(msg==0x14&&radii.ContainsKey(GetParent(h))&&GetClientRect(h,out var erase)){FillRect((nint)wp,ref erase,GetStockObject(4));return 1;}
        if(msg==0x46&&lp!=0&&GetClientRect(GetParent(h),out var client)){
            var position=Marshal.PtrToStructure<WindowPosition>(lp);
            if((position.Flags&2)==0){position.X=0;position.Y=0;}
            if((position.Flags&1)==0){position.Width=client.Width;position.Height=client.Height;}
            Marshal.StructureToPtr(position,lp,false);
        }
        return DefSubclassProc(h,msg,wp,lp);
    }
    internal static string Diagnostics(nint h)=>$"Style=0x{GetStyle(h,-16).ToInt64():X}; Ex=0x{GetStyle(h,-20).ToInt64():X}";
    private static nint Procedure(nint h,uint msg,nuint wp,nint lp,nuint id,nuint data)
    {
        if(msg is 0x83 or 0x85)return 0; // full client area; suppress the host's non-client highlight
        var result=DefSubclassProc(h,msg,wp,lp);
        if(msg==5)FitContent(h);
        if(msg is 5 or 0x47&&radii.TryGetValue(h,out var radius)&&Win32.GetWindowRect(h,out var bounds))SetCornerRadius(h,bounds.Width,bounds.Height,radius);
        if(msg is 0x86 or 0x31a){uint none=0xfffffffe;DwmSetWindowAttribute(h,34,ref none,4);}
        return msg==0x84&&result.ToInt64() is >=10 and <=17?1:result;
    }
}
