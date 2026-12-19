using System;
using System.Drawing;
using System.Runtime.InteropServices;
using TouchAssistant.Models;
namespace TouchAssistant.Native;
// A no-activate input surface under the controls. Alpha=1 keeps hit testing enabled.
internal sealed class GamepadShield:IDisposable
{
    [StructLayout(LayoutKind.Sequential)]private struct Paint{public nint Dc;public int Erase;public Win32.RECT Rect;public int Restore,Update;[MarshalAs(UnmanagedType.ByValArray,SizeConst=32)]public byte[] Reserved;}
    [DllImport("user32")]private static extern nint BeginPaint(nint h,out Paint p);
    [DllImport("user32")]private static extern bool EndPaint(nint h,ref Paint p);
    [DllImport("user32")]private static extern bool InvalidateRect(nint h,nint rect,bool erase);
    [DllImport("user32")]private static extern bool SetLayeredWindowAttributes(nint h,uint color,byte alpha,uint flags);
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern bool UnregisterClass(string name,nint module);
    private readonly GamepadShieldSettings settings;private readonly Win32.WndProc callback;private readonly string cls;
#if HYBRID_ACCEPTANCE_ONLY
    private readonly Func<bool>? presentationLive;private readonly Action? presentationAbort;private readonly PresentationTouchWindow? presentationTouch;private bool disposed;
#else
    private bool disposed;
#endif
    internal readonly nint Handle;private Win32.POINT position,start,initial;private uint pointer;private bool dragging,editing,resizing;private int initialWidth,initialHeight;private int width,height;
    public GamepadShield(GamepadShieldSettings settings,int index=0){this.settings=settings;Win32.GetCursorPos(out var point);var area=Win32.Monitor(point).rcWork;var scale=Win32.Scale(point);width=Math.Min(area.Width,(int)(settings.Width*scale));height=Math.Min(area.Height,(int)(settings.Height*scale));position=new(settings.X??area.Left+(area.Width-width)/2+(int)(index*36*scale),settings.Y??area.Top+(area.Height-height)/2+(int)(index*36*scale));Constrain();callback=Procedure;cls="TouchToys.GamepadShield."+Guid.NewGuid().ToString("N");var wc=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),hCursor=Win32.ArrowCursor,lpszClassName=cls};Win32.RegisterClass(ref wc);Handle=Win32.CreateWindowEx(0x08080088,cls,"",0x80000000,position.X,position.Y,width,height,0,0,wc.hInstance,0);TouchMessages.Register(Handle);Win32.SuppressFeedback(Handle);SetEditing(false);OverlayOrder.Register(Handle,-20);}
#if HYBRID_ACCEPTANCE_ONLY
    // Isolated shield: exact native rectangle, no configuration mutation,
    // foreground hook, global order registration, or watchdog.
    internal GamepadShield(NativeSettingsClient.GamepadNodeVisual node,IPresentationTouchContacts contacts,Func<bool> live,Action abort,Func<bool>? inputReady=null,Func<bool>? blockUntilReady=null){
        if(node.Key.Role!=GamepadPresentationNodeRole.Shield)throw new ArgumentException("Shield node required.");
        settings=new();presentationLive=live;presentationAbort=abort;
        position=new(node.X,node.Y);width=node.Width;height=node.Height;
        presentationTouch=new(contacts,abort,()=>!disposed&&live()&&(inputReady?.Invoke()??true)&&InputDesktopState.CanInteract(),p=>p.X>=position.X&&p.Y>=position.Y&&(long)p.X< (long)position.X+width&&(long)p.Y<(long)position.Y+height,blockUntilReady);
        callback=Procedure;cls="TouchToys.GamepadShield.Presentation."+Guid.NewGuid().ToString("N");
        var wc=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),hCursor=Win32.ArrowCursor,lpszClassName=cls};
        Win32.RegisterClass(ref wc);
        Handle=Win32.CreateWindowEx(0x08080088,cls,"TouchToys Native TEST - Gamepad shield",0x80000000,position.X,position.Y,width,height,0,0,wc.hInstance,0);
        if(Handle==0){UnregisterClass(cls,wc.hInstance);throw new InvalidOperationException("Shield window creation failed.");}
        try{
            Win32.SuppressFeedback(Handle);
            if(!SetLayeredWindowAttributes(Handle,0,1,2))throw new InvalidOperationException("Shield opacity unavailable.");
        }catch{Dispose();throw;}
    }
    internal bool ShowPresentation(){
        if(disposed||presentationLive==null||!presentationLive()||!InputDesktopState.CanInteract())return false;
        return Win32.SetWindowPos(Handle,-1,position.X,position.Y,width,height,0x50)&&Win32.IsWindowVisible(Handle)&&
            Win32.GetWindowRect(Handle,out var r)&&r.Left==position.X&&r.Top==position.Y&&r.Width==width&&r.Height==height;
    }
#endif
    private void Constrain(){var area=Win32.Monitor(position).rcWork;width=Math.Min(width,area.Width);height=Math.Min(height,area.Height);double dpi=Win32.Scale(position);settings.Width=width/dpi;settings.Height=height/dpi;position=new(Math.Clamp(position.X,area.Left,Math.Max(area.Left,area.Right-width)),Math.Clamp(position.Y,area.Top,Math.Max(area.Top,area.Bottom-height)));settings.X=position.X;settings.Y=position.Y;}
    private void CancelDrag(){dragging=false;Win32.ReleaseOwnedCapture(Handle);}
#if HYBRID_ACCEPTANCE_ONLY
    public void SetVisible(bool visible){if(disposed)return;CancelDrag();if(presentationLive!=null){if(!visible)Win32.ShowWindow(Handle,0);else if(!ShowPresentation())presentationAbort?.Invoke();return;}if(visible&&DesktopVisibility.CanShow(Handle))Win32.SetWindowPos(Handle,-1,position.X,position.Y,width,height,0x50);else DesktopVisibility.HideFeatureWindow(Handle);dragging=false;if(visible)OverlayOrder.Raise(Handle);}
#else
    public void SetVisible(bool visible){if(disposed)return;CancelDrag();if(visible&&DesktopVisibility.CanShow(Handle))Win32.SetWindowPos(Handle,-1,position.X,position.Y,width,height,0x50);else DesktopVisibility.HideFeatureWindow(Handle);dragging=false;if(visible)OverlayOrder.Raise(Handle);}
#endif
#if HYBRID_ACCEPTANCE_ONLY
    public void SetEditing(bool value){if(disposed||presentationLive!=null)return;CancelDrag();editing=value;SetLayeredWindowAttributes(Handle,0,value?(byte)55:(byte)1,2);InvalidateRect(Handle,0,false);}
#else
    public void SetEditing(bool value){if(disposed)return;CancelDrag();editing=value;SetLayeredWindowAttributes(Handle,0,value?(byte)55:(byte)1,2);InvalidateRect(Handle,0,false);}
#endif
    internal void Point(uint msg,uint id,Win32.POINT p){if(disposed)return;if(!editing||DesktopVisibility.Locked){CancelDrag();return;}if(msg==0x246&&!dragging){dragging=true;Win32.SetWindowPos(Handle,-1,0,0,0,0,0x13);pointer=id;start=p;initial=position;initialWidth=width;initialHeight=height;double dpi=Win32.Scale(position);resizing=p.X-position.X>width-32*dpi&&p.Y-position.Y>height-32*dpi;}if(!dragging||pointer!=id)return;if(resizing){double dpi=Win32.Scale(position);width=Math.Clamp(initialWidth+p.X-start.X,(int)(100*dpi),(int)(3840*dpi));height=Math.Clamp(initialHeight+p.Y-start.Y,(int)(80*dpi),(int)(2160*dpi));settings.Width=width/dpi;settings.Height=height/dpi;}else position=new(initial.X+p.X-start.X,initial.Y+p.Y-start.Y);Constrain();Win32.SetWindowPos(Handle,0,position.X,position.Y,width,height,0x14);InvalidateRect(Handle,0,false);if(msg==0x247)dragging=false;}
    private nint Procedure(nint h,uint msg,nuint w,nint l){
        if(disposed)return Win32.DefWindowProc(h,msg,w,l);
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationLive!=null){
            if(msg==0x240){TouchMessages.Read(w,l,(_,_,_)=>{});Win32.ShowWindow(h,0);presentationAbort?.Invoke();return 0;}
            if(msg==0x2e0){Win32.ShowWindow(h,0);presentationAbort?.Invoke();return 0;}
            if(msg is 0x207 or 0x208 or 0x209 or 0x20e or 0x20b or 0x20c or 0x20d)return 0;
            return presentationTouch!.Procedure(h,msg,w,l);
        }
#endif
        if(msg is 0x21 or 0x24b)return 3;
        if(msg==0x84){
            int screenX=(int)((long)l&0xffff);if(screenX>=32768)screenX-=65536;
            int screenY=(int)(((long)l>>16)&0xffff);if(screenY>=32768)screenY-=65536;
            int x=screenX-position.X,y=screenY-position.Y;double dpi=Win32.Scale(position);
            bool moveZone=y<=40*dpi;
            bool resizeZone=x>width-32*dpi&&y>height-32*dpi;
            // The settings window shares our UI thread. Leave its controls
            // clickable, but never make the shield's own move/resize handles
            // transparent: that was why a shield over Settings could not be moved.
            if(editing&&TouchAssistant.Services.WindowCatalog.SettingsHandle is var settingsWindow&&settingsWindow!=0&&Win32.IsWindowVisible(settingsWindow)&&Win32.GetWindowRect(settingsWindow,out var bounds)
                &&screenX>=bounds.Left&&screenX<bounds.Right&&screenY>=bounds.Top&&screenY<bounds.Bottom&&!moveZone&&!resizeZone)return -1;
            if(editing&&(moveZone||resizeZone))return 1;
            if(editing&&y>40*dpi&&x>8*dpi&&x<width-8*dpi&&y<height-8*dpi)return -1;
            return 1;
        }
        if(msg==0xf){var dc=BeginPaint(h,out var paint);try{using var g=Graphics.FromHdc(dc);g.Clear(Color.Black);if(editing){using var line=new Pen(Color.White,3);g.DrawRectangle(line,2,2,width-4,height-4);g.DrawLine(line,width-26,height-6,width-6,height-26);using var font=new Font("Microsoft YaHei UI",18,GraphicsUnit.Pixel);g.DrawString("防误触区域 · 拖动调整位置",font,Brushes.White,14,14);}}finally{EndPaint(h,ref paint);}return 0;}
        if(msg==0x240){TouchMessages.Read(w,l,(id,flags,p)=>Point((flags&2)!=0?0x246u:(flags&4)!=0?0x247u:0x245u,id,p));return 0;}
        if(msg is 0x245 or 0x246 or 0x247){if(Win32.GetPointerInfo((uint)w&0xffff,out var info)){if((info.pointerFlags&0x8000)!=0)CancelDrag();else Point(msg,info.pointerId,info.ptPixelLocation);}return 0;}
        if(msg is 0x201 or 0x200 or 0x202){if(((ulong)Win32.GetMessageExtraInfo()&0xffffff00)==0xff515700)return 0;Win32.GetCursorPos(out var p);if(msg==0x201){if(Win32.TryCapture(h)){Point(0x246,0,p);if(!dragging)Win32.ReleaseOwnedCapture(h);}}else if(dragging){Point(msg==0x202?0x247u:0x245u,0,p);if(msg==0x202)Win32.ReleaseOwnedCapture(h);}return 0;}
        if(msg is 0x204 or 0x205 or 0x207 or 0x208 or 0x20a or 0x20e)return 0;
        if(msg is 0x24c or 0x215)CancelDrag();
        return Win32.DefWindowProc(h,msg,w,l);
    }
    internal void CheckResizeAndMove()
    {
        SetEditing(true);var p=new Win32.POINT(position.X+width-4,position.Y+height-4);Point(0x246,77,p);Point(0x245,77,new(p.X+10000,p.Y+10000));Point(0x247,77,new(p.X+10000,p.Y+10000));
        var area=Win32.Monitor(position).rcWork;if(position.X+width>area.Right||position.Y+height>area.Bottom)throw new InvalidOperationException("Shield resize handle left the display");
        p=new(position.X+width-4,position.Y+height-4);Point(0x246,78,p);Point(0x245,78,new(p.X-width/2,p.Y-height/2));Point(0x247,78,new(p.X-width/2,p.Y-height/2));
        var previous=position;p=new(position.X+24,position.Y+20);Point(0x246,79,p);Point(0x245,79,new(p.X+20,p.Y+20));Point(0x247,79,new(p.X+20,p.Y+20));
        if(previous.X==position.X&&previous.Y==position.Y)throw new InvalidOperationException("Shield cannot move after resizing");
    }
#if HYBRID_ACCEPTANCE_ONLY
    public void Dispose(){if(disposed)return;disposed=true;CancelDrag();if(presentationLive==null)OverlayOrder.Remove(Handle);else Win32.ShowWindow(Handle,0);Win32.DestroyWindow(Handle);UnregisterClass(cls,Win32.GetModuleHandle(null));}
#else
    public void Dispose(){if(disposed)return;disposed=true;CancelDrag();OverlayOrder.Remove(Handle);Win32.DestroyWindow(Handle);UnregisterClass(cls,Win32.GetModuleHandle(null));}
#endif
}
