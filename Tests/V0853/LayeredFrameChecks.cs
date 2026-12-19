using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using TouchAssistant.Native;

internal static class LayeredFrameChecks {
    [DllImport("gdi32")] static extern uint GetObjectType(nint handle);
    [DllImport("user32")] static extern uint GetGuiResources(nint process,uint flags);
    [DllImport("kernel32")] static extern nint GetCurrentProcess();
    [DllImport("user32",EntryPoint="DestroyWindow")] static extern bool DestroyOutsideWrapper(nint window);
    internal static int Run(){
        nint window=0,image=0,detached=0;
        void Check(bool ok,string name){if(!ok)throw new Exception(name);Console.WriteLine("PASS "+name);}
        try{
            window=Win32.CreateWindowEx(0x080800A8,"STATIC","TouchToys hidden layered frame fixture",0x80000000,0,0,16,16,0,0,Win32.GetModuleHandle(null),0);
            Check(window!=0&&!Win32.IsWindowVisible(window),"hidden owned test window");
            Check(!Win32.ConfirmOwnedWindowsReleased(),"live owned window cannot confirm exit");
            using var bitmap=new Bitmap(16,16,PixelFormat.Format32bppPArgb);
            using(var g=Graphics.FromImage(bitmap))g.Clear(Color.FromArgb(160,90,120,150));
            image=bitmap.GetHbitmap(Color.FromArgb(0));
            var point=new Win32.POINT(20,30);
            Check(LayeredFrame.Present(window,bitmap,point,200),"owned bitmap presented");
            Check(LayeredFrame.PresentBorrowed(window,image,16,16,point,200)&&GetObjectType(image)==7,"borrowed bitmap survives presentation");
            Check(Win32.GetWindowRect(window,out var rect)&&rect.Left==20&&rect.Top==30&&rect.Width==16&&rect.Height==16,"original geometry unchanged");
            // The touchpad keeps the HBITMAP, not the source managed Bitmap.
            using(var temporary=new Bitmap(16,16,PixelFormat.Format32bppPArgb)){
                using(var g=Graphics.FromImage(temporary))g.Clear(Color.FromArgb(160,90,120,150));
                detached=temporary.GetHbitmap(Color.FromArgb(0));
            }
            Check(detached!=0&&LayeredFrame.PresentBorrowed(window,detached,16,16,point,200)&&GetObjectType(detached)==7,"borrowed HBITMAP remains valid after source bitmap disposal");
            Check(Win32.SetWindowPos(window,0,40,50,0,0,0x15)&&Win32.GetWindowRect(window,out var moved)&&moved.Left==40&&moved.Top==50&&moved.Width==16&&moved.Height==16&&GetObjectType(detached)==7,"position-only move retains layered dimensions and borrowed image");
            Check(Win32.DeleteObject(detached),"detached image released");detached=0;
            uint before=GetGuiResources(GetCurrentProcess(),0);
            bool success=true;
            for(int i=0;i<100;i++){
                success&=LayeredFrame.Present(window,bitmap,point,(byte)i);
                success&=LayeredFrame.PresentBorrowed(window,image,16,16,point,(byte)i);
            }
            uint after=GetGuiResources(GetCurrentProcess(),0);
            Check(success&&before==after&&GetObjectType(image)==7,"200 owned and borrowed frames leave GDI count unchanged");
            Check(!LayeredFrame.PresentBorrowed(window,image,0,16,point)&&!LayeredFrame.PresentBorrowed(window,0,16,16,point),"invalid input rejected");
            Check(Win32.DestroyWindow(window),"owned HWND destruction succeeds");var dead=window;window=0;
            Check(Win32.ConfirmOwnedWindowsReleased(),"destroyed HWND confirms retirement");
            before=GetGuiResources(GetCurrentProcess(),0);
            Check(!LayeredFrame.Present(dead,bitmap,point)&&!LayeredFrame.PresentBorrowed(dead,image,16,16,point)&&
                GetGuiResources(GetCurrentProcess(),0)==before&&GetObjectType(image)==7,"failed presentation releases only owned resources");
            Check(Win32.DeleteObject(image),"borrowed bitmap owner releases resource");image=0;
            Check(Win32.GraphicsReleaseConfirmed,"successful frame cleanup preserves graphics evidence");
            window=Win32.CreateWindowEx(0x080800A8,"STATIC","TouchToys hidden readback fixture",0x80000000,0,0,1,1,0,0,Win32.GetModuleHandle(null),0);
            Check(window!=0&&!Win32.ConfirmOwnedWindowsReleased(),"tracked native handle requires actual disappearance");
            Check(DestroyOutsideWrapper(window),"external owner destroys hidden fixture");window=0;
            Check(Win32.ConfirmOwnedWindowsReleased(),"owner readback retires HWND without wrapper notification");
            Check(!Win32.DeleteObject((nint)(-1))&&!Win32.GraphicsReleaseConfirmed,"actual GDI release failure sticks");
            Check(!Win32.DestroyWindow(dead)&&!Win32.ConfirmOwnedWindowsReleased(),"actual HWND release failure sticks");
            Check(!Win32.GraphicsReleaseConfirmed&&!Win32.ConfirmOwnedWindowsReleased(),"later checks cannot erase release failure");
            return 0;
        }catch(Exception e){Console.Error.WriteLine(e);return 1;}
        finally{if(detached!=0)Win32.DeleteObject(detached);if(image!=0)Win32.DeleteObject(image);if(window!=0)Win32.DestroyWindow(window);}
    }
}