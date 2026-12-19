using System.Reflection;
using System.Runtime.InteropServices;
using TouchAssistant.Native;

internal static class PanelShadowChecks
{
    [DllImport("user32")] static extern uint GetGuiResources(nint process,uint flags);
    [DllImport("kernel32")] static extern nint GetCurrentProcess();
    [DllImport("gdi32")] static extern uint GetObjectType(nint handle);
    private static nint Handle(PanelShadow shadow,string name)=>(nint)typeof(PanelShadow).GetField(name,BindingFlags.Instance|BindingFlags.NonPublic)!.GetValue(shadow)!;
    internal static int Run(){
        void Check(bool value,string label){if(!value)throw new Exception(label);Console.WriteLine("PASS "+label);}
        try{
#if DEBUG
            Console.WriteLine("COMPACT_RASTER "+System.Text.Json.JsonSerializer.Serialize(PanelShadow.CheckCompactRasters()));
            Console.WriteLine("COMPACT_TIMING "+System.Text.Json.JsonSerializer.Serialize(PanelShadow.CheckCompactTiming()));
#endif
            // GDI/GDI+ and window-class initialization have process-wide
            // caches. Warm the same hidden path before comparing lifetimes.
            using(var warm=new PanelShadow())Check(warm.Prepare(100,200,360,260,1,16),"hidden GDI warmup");
            uint baseline=GetGuiResources(GetCurrentProcess(),0);
            using(var shadow=new PanelShadow()){
                var window=Handle(shadow,"handle");
                Check(window!=0&&!Win32.IsWindowVisible(window)&&shadow.Prepare(100,200,360,260,1,16),"hidden real shadow prepared");
                var bitmap=Handle(shadow,"hBitmap");var dc=Handle(shadow,"memDc");
                Check(bitmap!=0&&GetObjectType(bitmap)==7&&dc!=0,"one selected HBITMAP remains after source bitmap disposal");
                uint cached=GetGuiResources(GetCurrentProcess(),0);
                Check(shadow.Prepare(100,200,360,260,1,16)&&bitmap==Handle(shadow,"hBitmap")&&dc==Handle(shadow,"memDc"),"same geometry reopen reuses native surface");
                Check(shadow.SetFrame(100,200,1),"alpha update");
                bool all=true;
                for(int i=0;i<200;i++)all&=shadow.SetFrame(100+i,200,1)&&shadow.SetFrame(100+i,200,1);
                Check(all&&Win32.GetWindowRect(window,out var rect)&&rect.Left==285&&rect.Top==186&&rect.Width==388&&rect.Height==288,"200 position-only/duplicate frames preserve geometry");
                Check(Handle(shadow,"hBitmap")==bitmap&&GetGuiResources(GetCurrentProcess(),0)==cached,"movement keeps GDI resources stable");
                Check(shadow.SetFrame(250,300,.28)&&Win32.GetWindowRect(window,out var next)&&next.Left==236&&next.Top==286,"combined position and alpha update");
                shadow.Hide();
                Check(shadow.Prepare(100,200,360,260,1.25,8)&&Win32.GetWindowRect(window,out var resized)&&resized.Width==396&&resized.Height==296,"DPI and radius change recreates surface");
                Check(!Win32.IsWindowVisible(window),"no visible fixture or input");
            }
            uint after=GetGuiResources(GetCurrentProcess(),0);bool graphics=Win32.GraphicsReleaseConfirmed,windows=Win32.ConfirmOwnedWindowsReleased();
            Console.WriteLine($"GDI baseline={baseline} after={after} graphics={graphics} windows={windows}");
            Check(after==baseline&&graphics&&windows,"all native shadow resources retired");
            Console.WriteLine("PANEL_SHADOW_OK");return 0;
        }catch(Exception error){Console.Error.WriteLine(error);return 1;}
    }
}