using System;
using System.Runtime.InteropServices;
using System.Text;
namespace TouchAssistant.Native;
internal static class WinUIBackend
{
    private const int Capacity=32768;
    private static bool unavailable;
    // Load only the sibling DLL from the installed app directory, never a search-path copy.
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport("TouchToysWinUIBridge.dll",EntryPoint="TT_WindowIdentityV1",CharSet=CharSet.Unicode,ExactSpelling=true)]
    private static extern int Identity(nint window,StringBuilder target,uint targetCapacity,StringBuilder path,uint pathCapacity);
    internal static bool TryWindowIdentity(nint window,out string target,out string path)
    {
        target=path="";
        if(unavailable)return false;
        try{
            var t=new StringBuilder(Capacity);var p=new StringBuilder(Capacity);
            int status=Identity(window,t,Capacity,p,Capacity);
            if(status!=1)return false;
            target=t.ToString();path=p.ToString();return true;
        }catch(DllNotFoundException){unavailable=true;}
        catch(EntryPointNotFoundException){unavailable=true;}
        catch(BadImageFormatException){unavailable=true;}
        return false;
    }
}