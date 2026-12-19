using System;
using System.IO;
using System.Runtime.InteropServices;
using TouchAssistant.Services;

namespace TouchAssistant.Native;

internal static class NativeTouchKeyboard
{
    // Windows touch keyboard host compatibility interface (not the OSK).
    [ComImport,Guid("37C994E7-432B-4834-A2F7-DCE1F13B834B"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface ITipInvocation { void Toggle(nint window); }
    [DllImport("user32")]private static extern nint GetDesktopWindow();
    public static void Toggle()
    {
        object? host=null;
        try{
            host=Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("4CE576FA-83DC-4F88-951C-9D0782B4E376"),true)!);
            ((ITipInvocation)host!).Toggle(GetDesktopWindow());
        }catch(COMException error){
            Diagnostics.Error(error,"NativeKeyboard.Toggle");
            // Starting TabTip may itself open the keyboard: never immediately toggle
            // again, which would close it on builds that auto-show during startup.
            string path=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonProgramFiles),"Microsoft Shared","ink","TabTip.exe");
            if(!File.Exists(path))throw new InvalidOperationException("系统触摸键盘组件不可用。",error);
            SystemControl.Launch(path);
            App.CurrentApp.Report("已启动触摸键盘服务；若未显示，请再点一次键盘按钮。");
        }finally{if(host!=null&&Marshal.IsComObject(host))Marshal.FinalReleaseComObject(host);}
    }
}
