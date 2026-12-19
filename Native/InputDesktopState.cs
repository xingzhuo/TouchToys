using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
namespace TouchAssistant.Native;

// Query the input desktop from the calling input thread, not from a delayed UI
// notification. Never change Windows' UAC policy or switch to its secure desktop.
internal static class InputDesktopState
{
    [DllImport("user32")] private static extern nint OpenInputDesktop(uint flags,bool inherit,uint access);
    [DllImport("user32")] private static extern bool CloseDesktop(nint desktop);
    [DllImport("user32",CharSet=CharSet.Unicode)] private static extern unsafe bool GetUserObjectInformation(nint h,int index,char* value,int bytes,out int needed);
    private static int closeFault;
#if DEBUG
    internal static Action<string>? DebugMemorySample;
    private static void Sample(string stage)=>DebugMemorySample?.Invoke("input desktop: "+stage);
#endif
    internal static bool ReleaseConfirmed=>System.Threading.Volatile.Read(ref closeFault)==0;

    [ThreadStatic] private static nint lastForeground;
    [ThreadStatic] private static bool consentForeground;
#if HINT_LIFECYCLE_CHECKS
    internal static int TestAvailable=-1;
#endif
    internal static bool OrdinaryName(ReadOnlySpan<char> buffer){
        int end=buffer.IndexOf('\0');
        return end==7&&buffer[..end].Equals("Default",StringComparison.OrdinalIgnoreCase);
    }
    internal static unsafe bool CanInteract()
    {
#if HINT_LIFECYCLE_CHECKS
        int test=System.Threading.Volatile.Read(ref TestAvailable);if(test>=0)return test!=0;
#endif
#if DEBUG
        Sample("before OpenInputDesktop");
#endif
        var desktop=OpenInputDesktop(0,false,1);if(desktop==0){
#if DEBUG
            Sample("OpenInputDesktop denied");
#endif
            return false;
        }bool closed=false;
        try{
            Span<char> name=stackalloc char[256];
            name.Clear();
            fixed(char* first=name){
                if(!GetUserObjectInformation(desktop,2,first,name.Length*sizeof(char),out int needed)||needed<sizeof(char)||needed%sizeof(char)!=0||needed>name.Length*sizeof(char)||!OrdinaryName(name[..(needed/sizeof(char))]))return false;
            }
        }finally{closed=CloseDesktop(desktop);if(!closed)System.Threading.Interlocked.Exchange(ref closeFault,1);}
#if DEBUG
        Sample("desktop queried and closed");
#endif
        if(!closed)return false;
        // Also yield to UAC when Windows is configured to prompt without dimming.
        var foreground=Win32.GetForegroundWindow();
        if(foreground!=lastForeground){
            lastForeground=foreground;consentForeground=false;
            if(foreground!=0){Win32.GetWindowThreadProcessId(foreground,out uint pid);
#if DEBUG
                Sample("before foreground process lookup");
#endif
                try{using var process=Process.GetProcessById((int)pid);consentForeground=string.Equals(process.ProcessName,"consent",StringComparison.OrdinalIgnoreCase);}catch(ArgumentException){}catch(InvalidOperationException){}catch(System.ComponentModel.Win32Exception){}
#if DEBUG
                Sample("after foreground process lookup");
#endif
            }
        }
        return !consentForeground;
    }
}
