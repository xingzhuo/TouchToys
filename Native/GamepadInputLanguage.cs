using System;
using System.Threading;
using System.Threading.Tasks;
using System.Runtime.InteropServices;
using TouchAssistant.Core;

namespace TouchAssistant.Native;

// A shortcut preserves its original foreground layout/IME only while that
// exact window and focus are still current on the ordinary input desktop.
internal static class GamepadInputLanguage
{
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern nint LoadKeyboardLayout(string name,uint flags);
    [DllImport("user32")]private static extern nint GetKeyboardLayout(uint thread);
    [DllImport("user32")]private static extern uint GetWindowThreadProcessId(nint window,out uint pid);
    [DllImport("user32")]private static extern bool GetGUIThreadInfo(uint thread,ref GUITHREADINFO info);
    [DllImport("user32",CharSet=CharSet.Unicode,SetLastError=true)]private static extern nint SendMessageTimeout(nint window,uint message,nuint wParam,nint lParam,uint flags,uint timeout,out nuint result);
    [DllImport("imm32")]private static extern nint ImmGetContext(nint window);
    [DllImport("imm32")]private static extern bool ImmReleaseContext(nint window,nint context);
    [DllImport("imm32")]private static extern bool ImmGetConversionStatus(nint context,out uint conversion,out uint sentence);
    [StructLayout(LayoutKind.Sequential)]private struct GUITHREADINFO{public int cbSize;public int flags;public nint hwndActive,hwndFocus,hwndCapture,hwndMenuOwner,hwndMoveSize,hwndCaret;public int left,top,right,bottom;}
    private const uint SMTO_ABORTIFHUNG=0x0002,SMTO_BLOCK=0x0001,IME_CMODE_NATIVE=0x0001;
    [DllImport("imm32")]private static extern bool ImmGetOpenStatus(nint context);
    [DllImport("imm32")]private static extern bool ImmSetOpenStatus(nint context,bool open);
    [DllImport("imm32")]private static extern bool ImmSetConversionStatus(nint context,uint conversion,uint sentence);
    [DllImport("user32")]private static extern bool IsWindow(nint window);

    private static readonly AsyncWorkLifetime lifetime=new();
    private static int shortcuts,restoreFault;
    private static long restoreUntil;
    private static void Fault(string stage="unknown"){Interlocked.Exchange(ref restoreFault,1);TouchAssistant.Services.Diagnostics.State("OriginalHost.InputLanguageFault",stage);}
    internal static void BeginHostExit()=>_=lifetime.Close();
    internal static async Task<bool> ConfirmHostExitAsync()
    {
        try{await lifetime.Close().WaitAsync(TimeSpan.FromSeconds(2));}
        catch(TimeoutException){return false;}
        return Volatile.Read(ref restoreFault)==0;
    }
    internal sealed record Snapshot(nint Window,nint Focus,uint Thread,uint Process,nint Layout,bool HasIme,uint Conversion,uint Sentence,bool Open);
    private static bool Safe()=>!DesktopVisibility.Locked&&InputDesktopState.CanInteract();
    private static bool SameWindow(nint window,uint thread,uint process)=>window!=0&&IsWindow(window)&&GetWindowThreadProcessId(window,out uint pid)==thread&&pid==process;
    private static nint Focus(uint thread,nint window)
    {
        var gui=new GUITHREADINFO{cbSize=Marshal.SizeOf<GUITHREADINFO>()};
        return GetGUIThreadInfo(thread,ref gui)?(gui.hwndFocus!=0?gui.hwndFocus:window):0;
    }
    private static bool IdenticalTarget(Snapshot s)=>Safe()&&SameWindow(s.Window,s.Thread,s.Process)&&SameWindow(s.Focus,s.Thread,s.Process);
    private static bool Current(Snapshot s)=>IdenticalTarget(s)&&Win32.GetForegroundWindow()==s.Window&&Focus(s.Thread,s.Window)==s.Focus;
    private static void ReleaseIme(nint focus,nint ime){if(!ImmReleaseContext(focus,ime))Fault("IME context release");}
    private static Snapshot? Read()
    {
        if(!Safe())return null;
        var window=Win32.GetForegroundWindow();uint thread=GetWindowThreadProcessId(window,out uint pid);
        if(window==0||thread==0||pid==Environment.ProcessId)return null;
        var focus=Focus(thread,window);var layout=GetKeyboardLayout(thread);
        if(!SameWindow(focus,thread,pid)||layout==0){Fault("snapshot window/layout identity");return null;}
        nint ime=ImmGetContext(focus);uint conversion=0,sentence=0;bool has=false,open=false;
        if(ime!=0){try{has=ImmGetConversionStatus(ime,out conversion,out sentence);open=ImmGetOpenStatus(ime);if(!has)Fault("snapshot IME conversion read");}finally{ReleaseIme(focus,ime);}}
        var snapshot=new Snapshot(window,focus,thread,pid,layout,has,conversion,sentence,open);
        if(Current(snapshot))return snapshot;Fault("foreground changed during snapshot");return null;
    }
    internal static RestoreScope? Preserve()
    {
        var lease=lifetime.Enter();if(lease==null)return null;
        Interlocked.Increment(ref shortcuts);
        try{return new RestoreScope(lease,Read());}
        catch{Fault("snapshot exception");lease.Dispose();Interlocked.Decrement(ref shortcuts);throw;}
    }
    internal sealed class RestoreScope:IDisposable
    {
        private IDisposable? lease;
        private readonly Snapshot? snapshot;
        private int attempted;
        internal RestoreScope(IDisposable work,Snapshot? value){lease=work;snapshot=value;}
        internal void MarkAttempted()=>Volatile.Write(ref attempted,1);
        public void Dispose()
        {
            var work=Interlocked.Exchange(ref lease,null);if(work==null)return;
            try{if(Volatile.Read(ref attempted)!=0&&snapshot is {} s&&!Restore(s))Fault("shortcut restore/readback");}
            catch(Exception error){Fault("shortcut restore exception");TouchAssistant.Services.Diagnostics.Error(error,"Input.LanguageRestore");}
            finally{Volatile.Write(ref restoreUntil,Environment.TickCount64+250);Interlocked.Decrement(ref shortcuts);work.Dispose();}
        }
    }
    private static bool Restore(Snapshot s)
    {
        bool ReadAllowed()=>IdenticalTarget(s);
        bool Allowed()=>Current(s);
        if(!VerifiedStateRestore.TryRestore<nint>(s.Layout,ReadAllowed,Allowed,()=>GetKeyboardLayout(s.Thread) is var l&&l!=0?l:null,
            value=>SendMessageTimeout(s.Window,0x50,0,value,SMTO_ABORTIFHUNG|SMTO_BLOCK,50,out _)!=0))return false;
        if(!s.HasIme)return true;
        if(!ReadAllowed())return false;
        var ime=ImmGetContext(s.Focus);if(ime==0)return false;
        try{
            (uint,uint)? Conversion()=>ImmGetConversionStatus(ime,out uint c,out uint sentence)?(c,sentence):null;
            bool conversion=VerifiedStateRestore.TryRestore((s.Conversion,s.Sentence),ReadAllowed,Allowed,Conversion,value=>ImmSetConversionStatus(ime,value.Item1,value.Item2));
            if(!conversion)return false;
            bool open=VerifiedStateRestore.TryRestore<bool>(s.Open,ReadAllowed,Allowed,()=>ImmGetOpenStatus(ime),value=>ImmSetOpenStatus(ime,value));
            return open&&ReadAllowed()&&Conversion()==(s.Conversion,s.Sentence)&&ImmGetOpenStatus(ime)==s.Open&&GetKeyboardLayout(s.Thread)==s.Layout&&ReadAllowed();
        }finally{ReleaseIme(s.Focus,ime);}
    }
    internal static void EnsureEnglish()
    {
        using var work=lifetime.Enter();if(work==null||Volatile.Read(ref shortcuts)>0||Environment.TickCount64<Volatile.Read(ref restoreUntil)||!Safe())return;
        var window=Win32.GetForegroundWindow();if(window==0)return;
        uint thread=GetWindowThreadProcessId(window,out uint pid);if(thread==0||pid==Environment.ProcessId)return;
        if(IsEnglish(thread,window))return;
        bool Allowed()=>!lifetime.Closed&&Volatile.Read(ref shortcuts)==0&&Safe()&&Win32.GetForegroundWindow()==window&&SameWindow(window,thread,pid);
        if(!Allowed())return;
        // AutoSwitchEnglish is an explicit user setting, not a temporary
        // ownership lease. Do not unload a system layout still used by apps.
        var layout=LoadKeyboardLayout("00000409",0x80);if(layout==0||!Allowed())return;
        if(SendMessageTimeout(window,0x50,0,layout,SMTO_ABORTIFHUNG|SMTO_BLOCK,30,out _)==0||
            !Allowed()||GetKeyboardLayout(thread)!=layout)Fault("explicit English layout readback");
    }
    private static bool IsEnglish(uint thread,nint window)
    {
        long keyboard=GetKeyboardLayout(thread);int language=(int)(keyboard&0xffff);
        if((language&0xff)==0x09)return true;
        nint focus=Focus(thread,window);if(focus==0)return false;
        nint context=ImmGetContext(focus);if(context==0)return false;
        try{return ImmGetConversionStatus(context,out uint conversion,out _)&&(conversion&IME_CMODE_NATIVE)==0;}
        finally{ReleaseIme(focus,context);}
    }
}
