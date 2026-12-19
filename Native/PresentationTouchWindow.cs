using System;
namespace TouchAssistant.Native;

// Shared WM_POINTER transport for isolated legacy overlay presentations.
internal sealed class PresentationTouchWindow {
    private readonly IPresentationTouchContacts contacts;
    private readonly Action abort;
    private readonly Func<bool> active;
    private readonly Func<Win32.POINT,bool> hit;
    private readonly Func<bool>? blockUntilReady;
    internal PresentationTouchWindow(Action<uint,int,int> forward,Action abort,Func<bool> active,Func<Win32.POINT,bool> hit){
        contacts=new PresentationTouchContacts(forward,abort);this.abort=abort;this.active=active;this.hit=hit;
    }
    internal PresentationTouchWindow(IPresentationTouchContacts contacts,Action abort,Func<bool> active,Func<Win32.POINT,bool> hit,Func<bool>? blockUntilReady=null){
        this.contacts=contacts;this.abort=abort;this.active=active;this.hit=hit;this.blockUntilReady=blockUntilReady;
    }
    internal bool MidpointIdle=>contacts is PresentationTouchContacts c&&c.Idle;
    internal void Reset()=>contacts.Reset();
    internal nint Procedure(nint h,uint msg,nuint wp,nint lp){
        // Gamepad shared startup: intercept rather than pass through while
        // the visible composition has not produced its first current frame.
        // Never forward a partial contact begun before admission.
        if(blockUntilReady?.Invoke()==true){
            if(msg==0x84)return 1;
            if(msg is 0x245 or 0x246 or 0x247){if(msg==0x246)abort();return 0;}
        }
        if(msg==0x84)return active()?1:-1;
        if(msg is 0x21 or 0x24B)return 3;
        if(msg==0x10){contacts.Cancel();abort();return 0;}
        // Native center controls DPI. A DPI boundary is not a contact cancellation.
        if(msg==0x2E0)return 0;
        if(msg is 0x7E or 0x1A){contacts.Cancel();abort();return 0;}
        if(msg is 0x245 or 0x246 or 0x247){
            uint id=(uint)wp&0xffff;
            if(!Win32.GetPointerInfo(id,out var info)||info.pointerType!=2||(info.pointerFlags&0x8000)!=0){contacts.Lost(id);return 0;}
            var p=info.ptPixelLocation;
            if(msg==0x246){if(active())contacts.Down(id,p.X,p.Y,hit(p));}
            else if(msg==0x247)contacts.Up(id,p.X,p.Y);
            else if((info.pointerFlags&4)==0)contacts.Lost(id);
            else contacts.Move(id,p.X,p.Y);
            return 0;
        }
        if(msg==0x24C){contacts.Lost((uint)wp&0xffff);return 0;}
        if(msg is 0x1F or 0x215){contacts.CancelAll();return 0;}
        if(msg is 0x200 or 0x201 or 0x202 or 0x203 or 0x204 or 0x205 or 0x206 or 0x20A or 0x119 or 0x11A)return 0;
        return Win32.DefWindowProc(h,msg,wp,lp);
    }
}
