using System;
using System.Runtime.InteropServices;
namespace TouchAssistant.Native;

// Like CaptionTouchGuard, keep touch here and explicitly forward real mouse input.
// Resolve the underlying window without leaving a timer-based hole in touch input.
internal sealed class SideEdgeMouseRelay : IDisposable
{
    [StructLayout(LayoutKind.Sequential)] private struct InputSource { public int Device, Origin; }
    [DllImport("user32")] private static extern bool GetCurrentInputMessageSource(out InputSource source);
    [DllImport("user32")] private static extern nint GetMessageExtraInfo();
    [DllImport("user32")] private static extern nint WindowFromPoint(Win32.POINT point);
    [DllImport("user32")] private static extern bool ScreenToClient(nint h, ref Win32.POINT point);
    [DllImport("user32")] private static extern bool ClientToScreen(nint h, ref Win32.POINT point);
    [DllImport("user32")] private static extern bool PostMessage(nint h,uint m,nuint w,nint l);
    [DllImport("user32")] private static extern nint SendMessageTimeout(nint h,uint m,nuint w,nint l,uint flags,uint timeout,out nuint result);
    [DllImport("user32")] private static extern nint GetAncestor(nint h,uint flags);
    [DllImport("user32")] private static extern bool SetForegroundWindow(nint h);
    [DllImport("user32")] private static extern nint GetCapture();
    [DllImport("user32")] private static extern bool IsWindow(nint h);
    private readonly nint window;
    private readonly WindowPassthroughBit transparentBit;
    private nint pressedTarget;
    private nuint pressedHit;
    private uint postedButtons;
    private bool disposed;
    private static int releaseFault;
    internal static bool ReleaseConfirmed=>System.Threading.Volatile.Read(ref releaseFault)==0;
    private static void RecordFailure()=>System.Threading.Interlocked.Exchange(ref releaseFault,1);
    internal static uint ApplyPostedButton(uint pending,uint message,nuint keys,bool posted){
        if(!posted)return pending;
        uint bit=message switch{0x201 or 0x202 or 0x203=>1u,0x204 or 0x205 or 0x206=>2u,0x207 or 0x208 or 0x209=>4u,0x20B or 0x20C or 0x20D=>(keys>>16)==1?8u:16u,_=>0u};
        return message is 0x202 or 0x205 or 0x208 or 0x20C?pending&~bit:pending|bit;
    }
    internal SideEdgeMouseRelay(nint window) { this.window=window;transparentBit=new(window); DesktopVisibility.Changed+=Cancel; }
    private static nint Position(Win32.POINT p)=>(nint)((uint)(ushort)p.X|((uint)(ushort)p.Y<<16));
    internal bool Handle(uint message,nuint w,nint l=0)
    {
        if(disposed)return false;
        if(message is 0x1F or 0x215){Cancel();return false;}
        if(message<0x200||message>0x20E)return false;
        if((unchecked((ulong)GetMessageExtraInfo().ToInt64())&0xffffff00UL)==0xff515700UL||
           (GetCurrentInputMessageSource(out var source)&&source.Device is not (0 or 2)))return true;
        if(DesktopVisibility.Locked||!InputDesktopState.CanInteract()){Cancel();return true;}
        bool wheel=message is 0x20A or 0x20E;
        var point=new Win32.POINT(unchecked((short)(long)l),unchecked((short)((long)l>>16)));
        if(!wheel&&!ClientToScreen(window,ref point))return true;
        nint target=pressedTarget; nuint hit=pressedHit;
        if(target==0){
            bool restored=false,applied=false;
            try{applied=transparentBit.Apply();if(applied)target=WindowFromPoint(point);}
            finally{restored=transparentBit.Restore();if(!restored)RecordFailure();}
            if(!applied){RecordFailure();return true;}
            if(!restored||target==0||target==window||!IsWindow(target))return true;
            if(SendMessageTimeout(target,0x84,0,Position(point),2,50,out hit)==0)return true;
        }
        if(!IsWindow(target)){Cancel();return true;}
        bool down=message is 0x201 or 0x203 or 0x204 or 0x206 or 0x207 or 0x209 or 0x20B or 0x20D;
        bool up=message is 0x202 or 0x205 or 0x208 or 0x20C;
        if(down){SetForegroundWindow(GetAncestor(target,2));if(!Win32.TryCapture(window)){Cancel();return true;}pressedTarget=target;pressedHit=hit;}
        uint forwarded=message; nuint keys=w;
        if(!wheel&&hit!=1){
            forwarded=message==0x200?0xA0:message-0x160;
            keys=message is 0x20B or 0x20C or 0x20D ? (w&0xffff0000)|hit : hit;
        }else if(!wheel)ScreenToClient(target,ref point);
        bool posted=PostMessage(target,forwarded,keys,Position(point));
        postedButtons=ApplyPostedButton(postedButtons,message,w,posted);
        if((down&&posted&&GetCapture()!=window)||(up&&!posted&&postedButtons!=0))RecordFailure();
        if(up&&(w&0x73)==0)Cancel();
        return true;
    }
    private void Cancel(){
        // Do not synthesize clicks on a possibly changed external target. An
        // accepted down without its up remains unconfirmed on cancellation.
        if(postedButtons!=0)RecordFailure();postedButtons=0;pressedTarget=0;pressedHit=0;if(!transparentBit.Restore())RecordFailure();
        if(!Win32.ReleaseOwnedCapture(window))RecordFailure();
    }
    public void Dispose(){if(disposed)return;disposed=true;DesktopVisibility.Changed-=Cancel;Cancel();}
}
