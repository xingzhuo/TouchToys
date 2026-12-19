using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using Microsoft.UI.Dispatching;
using TouchAssistant.Core;
using TouchAssistant.Models;
using TouchAssistant.Services;
namespace TouchAssistant.Native;
// Each joystick owns a small non-activating window. No full-screen surface or idle animation.
internal sealed class MouseJoystickWindow:IDisposable
{
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern bool UnregisterClass(string name,nint module);
    private readonly Action<PadEvent>? testOutput;private readonly SettingsStore store;private readonly bool right;private readonly MouseStick stick=new();private readonly OverlayTimer timer;
    private readonly Win32.WndProc callback;private readonly nint handle;private readonly string cls="TouchToys.MouseStick."+Guid.NewGuid().ToString("N");private readonly MousePassthrough mousePass;
    private Win32.POINT position;private double scale=1,remainderX,remainderY;private bool shown,held,resetting;private string stamp="";
    private const int GripHeight=24;
    private readonly ShakeDetector shake=new();
    private uint? gripPointer;
    private Win32.POINT gripStart,gripPosition;
    private int GripPixels=>(int)Math.Ceiling(GripHeight*scale);
    private MouseJoystickOptions Options=>right?store.Value.MouseJoysticks.RightDrag:store.Value.MouseJoysticks.Pointer;
    public event Action<GestureAction,Win32.POINT>? Trigger;
    public MouseJoystickWindow(SettingsStore store,bool right,Action<PadEvent>? testOutput=null){this.testOutput=testOutput;this.store=store;this.right=right;callback=Procedure;var wc=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),lpszClassName=cls};Win32.RegisterClass(ref wc);handle=Win32.CreateWindowEx(0x08080088,cls,right?"右键鼠标摇杆":"鼠标摇杆",0x80000000,0,0,80,80,0,0,wc.hInstance,0);Win32.SuppressFeedback(handle);TouchMessages.Register(handle);OverlayOrder.Register(handle,-5);mousePass=new(handle,()=>true,()=>shown&&(stick.Active||gripPointer.HasValue));timer=new OverlayTimer(DispatcherQueue.GetForCurrentThread());timer.Interval=TimeSpan.FromMilliseconds(16);timer.Tick+=(_,_)=>{if(disposed)return;if(!shown||!stick.Moving||DesktopVisibility.Locked){Cancel();return;}remainderX+=stick.DX*12*scale;remainderY+=stick.DY*12*scale;int x=(int)remainderX,y=(int)remainderY;remainderX-=x;remainderY-=y;if(testOutput!=null)testOutput(new("Move",x,y));else KeyboardInput.Move(x,y);};stick.Changed+=Changed;stick.Saved+=StickSaved;stick.Tap+=StickTap;store.Changed+=Sync;Sync();}
    private bool disposed;
    private VisualFrameGate<MouseStickRasterKey> frame;
    private void Sync(){if(disposed)return;var o=Options;string next=$"{o.X}:{o.Y}:{o.Size}:{o.Opacity}";if(next==stamp)return;stamp=next;Cancel();Win32.GetCursorPos(out var pointer);var area=Win32.Monitor(pointer).rcWork;position=new(o.X??(right?area.Left+40:area.Right-160),o.Y??area.Bottom-220);scale=Win32.Scale(position);stick.Size=o.Size;Constrain();stick.X=position.X/scale+stick.Size/2;stick.Y=position.Y/scale+stick.Size/2;Draw();}
    private void Constrain(){var area=Win32.Monitor(position).rcWork;int size=(int)Math.Ceiling(stick.Size*scale);int top=area.Top+GripPixels;position=new(Math.Clamp(position.X,area.Left,Math.Max(area.Left,area.Right-size)),Math.Clamp(position.Y,top,Math.Max(top,area.Bottom-size)));}
    private void StickSaved(){if(disposed||!shown)return;Options.X=position.X;Options.Y=position.Y;Options.Size=stick.Size;store.Save();}
    private void StickTap(){if(!disposed&&shown&&!DesktopVisibility.Locked&&(testOutput!=null||InputDesktopState.CanInteract()))Trigger?.Invoke(Options.Tap,new(position.X+(int)(Options.Size*scale/2),position.Y+(int)(Options.Size*scale/2)));}
    private void Changed(){if(disposed||resetting||!shown)return;position=new((int)Math.Round((stick.X-stick.Size/2)*scale),(int)Math.Round((stick.Y-stick.Size/2)*scale));Constrain();stick.X=position.X/scale+stick.Size/2;stick.Y=position.Y/scale+stick.Size/2;if(right&&held!=stick.Moving){held=stick.Moving;if(testOutput!=null)testOutput(new(held?"Down":"Up",Button:0x202));else KeyboardInput.Held(new[]{0x202},held);}if(stick.Moving)timer.Start();else timer.Stop();Draw();}
    private void Cancel(){gripPointer=null;shake.Reset(0,0,0);timer.Stop();resetting=true;try{stick.Reset();}finally{resetting=false;}if(held){held=false;if(testOutput!=null)testOutput(new("Up",Button:0x202));else KeyboardInput.Held(new[]{0x202},false);}remainderX=remainderY=0;}
    public void SetVisible(bool visible){if(disposed||shown==visible)return;shown=visible;if(!visible)Cancel();Win32.ShowWindow(handle,visible?4:0);if(visible){Draw();OverlayOrder.Raise(handle);}}
    private void Point(uint m,uint id,Win32.POINT p,bool cancelled=false)
    {
        if(disposed)return;
        if(cancelled||!shown||DesktopVisibility.Locked){Cancel();return;}
        if(gripPointer.HasValue&&gripPointer!=id)return;
        if(m==0x246&&!stick.Active&&testOutput==null)MousePassthrough.RestoreMousePosition();
        if(m==0x246&&p.Y<position.Y&&p.Y>=position.Y-GripPixels&&p.X>=position.X&&p.X<=position.X+stick.Size*scale){
            Cancel();gripPointer=id;gripStart=p;gripPosition=position;shake.Reset(p.X/scale,p.Y/scale,Environment.TickCount64);Draw();return;
        }
        if(gripPointer==id){
            if(m==0x245&&Options.ShakeToClose&&shake.Add(p.X/scale,p.Y/scale,Environment.TickCount64)){
                Options.Enabled=false;SetVisible(false);store.Save();return;
            }
            position=new(gripPosition.X+p.X-gripStart.X,gripPosition.Y+p.Y-gripStart.Y);Constrain();
            stick.X=position.X/scale+stick.Size/2;stick.Y=position.Y/scale+stick.Size/2;
            Win32.SetWindowPos(handle,0,position.X,position.Y-GripPixels,0,0,0x15);
            if(m==0x247){gripPointer=null;Options.X=position.X;Options.Y=position.Y;store.Save();}
            return;
        }
        stick.Feed(m,id,p.X/scale,p.Y/scale,Environment.TickCount64);
    }
    [DllImport("user32")]private static extern nint SetCursor(nint cursor);
    private nint Procedure(nint h,uint m,nuint w,nint l){if(disposed)return Win32.DefWindowProc(h,m,w,l);if(m is 0x47 or 0x18 or 0x7e or 0x2e0 or 0x1a or 0x31a or 0x31e)frame.Invalidate();try{if(m==0x20&&(stick.Active||gripPointer.HasValue)){SetCursor(0);return 1;}if(m is 0x21 or 0x24b)return 3;if(m==0x240){TouchMessages.Read(w,l,(id,f,p)=>Point((f&2)!=0?0x246u:(f&4)!=0?0x247u:0x245u,id,p));return 0;}if(m is 0x245 or 0x246 or 0x247){if(Win32.GetPointerInfo((uint)w&0xffff,out var p)&&p.pointerType is 2 or 3)Point(m,p.pointerId,p.ptPixelLocation,(p.pointerFlags&0x8000)!=0);return 0;}if(m is 0x24c or 0x215)Cancel();}catch(Exception e){Diagnostics.Error(e,"MouseJoystick.Input");Cancel();}return Win32.DefWindowProc(h,m,w,l);}
    private void Draw(string? preview=null){if(disposed)return;int size=(int)Math.Ceiling(stick.Size*scale),gripPixels=GripPixels;
        var raster=new MouseStickRasterKey(size,gripPixels,scale,stick.DX,stick.DY);var point=new Win32.POINT(position.X,position.Y-gripPixels);byte opacity=(byte)Math.Round(Options.Opacity*255);
        var plan=frame.Plan(raster,point.X,point.Y,opacity,preview!=null);
        if(plan==VisualFramePlan.Skip)return;
        frame.Invalidate();
        if(plan==VisualFramePlan.Move&&Win32.SetWindowPos(handle,0,point.X,point.Y,0,0,0x15)){frame.Presented(raster,point.X,point.Y,opacity);return;}
        using var bitmap=new Bitmap(size,size+gripPixels,PixelFormat.Format32bppPArgb);using(var g=Graphics.FromImage(bitmap)){g.SmoothingMode=SmoothingMode.AntiAlias;
        using(var grip=new Pen(Color.FromArgb(130,35,39,47),(float)(14*scale)){StartCap=LineCap.Round,EndCap=LineCap.Round})g.DrawLine(grip,size/2f-(float)(9*scale),GripPixels/2f,size/2f+(float)(9*scale),GripPixels/2f);
        using(var mark=new Pen(Color.FromArgb(210,255,255,255),(float)(3*scale)){StartCap=LineCap.Round,EndCap=LineCap.Round})g.DrawLine(mark,size/2f-(float)(8*scale),GripPixels/2f,size/2f+(float)(8*scale),GripPixels/2f);
        g.TranslateTransform(0,GripPixels);float r=size/2f;using var fill=new SolidBrush(Color.FromArgb(100,35,39,47));using var line=new Pen(Color.FromArgb(130,255,255,255),(float)scale);g.FillEllipse(fill,1,1,size-2,size-2);g.DrawEllipse(line,1,1,size-2,size-2);float knob=r*.42f,x=r+(float)stick.DX*r*.5f,y=r+(float)stick.DY*r*.5f;using var thumb=new SolidBrush(Color.FromArgb(160,255,255,255));g.FillEllipse(thumb,x-knob,y-knob,knob*2,knob*2);if(right){using var arc=new Pen(Color.FromArgb(210,255,255,255),(float)(2*scale));g.DrawArc(arc,5,5,size-10,size-10,-80,160);}}
        if(preview!=null)bitmap.Save(preview,ImageFormat.Png);
        if(LayeredFrame.Present(handle,bitmap,point,opacity))frame.Presented(raster,point.X,point.Y,opacity);}
    internal async System.Threading.Tasks.Task CheckGripAsync()
    {
        if(testOutput==null)throw new InvalidOperationException("Grip check requires isolated input recorder");
        Options.Enabled=true;Options.ShakeToClose=true;SetVisible(true);
        var center=new Win32.POINT(position.X+(int)(stick.Size*scale/2),position.Y+(int)(stick.Size*scale/2));
        Point(0x246,301,center);Point(0x245,301,new(center.X+25,center.Y));await System.Threading.Tasks.Task.Delay(40);
        var anchor=new Win32.POINT(position.X+(int)(stick.Size*scale/2),position.Y-GripPixels/2);int beforeX=position.X,beforeY=position.Y;
        Point(0x246,302,anchor);if(timer.IsRunning||held||stick.Active)throw new InvalidOperationException("拖动横条没有释放鼠标输入");
        var target=new Win32.POINT(anchor.X+30,anchor.Y+20);Point(0x245,302,target);Point(0x247,302,target);
        if(position.X!=beforeX+30||position.Y!=beforeY+20||Options.X!=position.X||Options.Y!=position.Y)throw new InvalidOperationException("拖动横条没有保存位置");
        Draw(System.IO.Path.Combine(AppContext.BaseDirectory,right?"mouse-grip-right.png":"mouse-grip-pointer.png"));
        anchor=new(position.X+(int)(stick.Size*scale/2),position.Y-GripPixels/2);Options.ShakeToClose=false;
        Point(0x246,303,anchor);foreach(int offset in new[]{40,-40,40,-40})Point(0x245,303,new(anchor.X+(int)(offset*scale),anchor.Y));
        if(!shown||!Options.Enabled)throw new InvalidOperationException("关闭晃动开关后仍触发关闭");Point(0x247,303,anchor);
        Options.ShakeToClose=true;anchor=new(position.X+(int)(stick.Size*scale/2),position.Y-GripPixels/2);
        Point(0x246,304,anchor);foreach(int offset in new[]{40,-40,40,-40})Point(0x245,304,new(anchor.X+(int)(offset*scale),anchor.Y));
        if(shown||Options.Enabled||held||timer.IsRunning||gripPointer.HasValue)throw new InvalidOperationException("晃动关闭后没有完整释放摇杆");
    }
    internal async System.Threading.Tasks.Task CheckAsync(){Win32.GetCursorPos(out var fixturePointer);var fixtureArea=Win32.Monitor(fixturePointer).rcWork;Options.X=fixtureArea.Left+fixtureArea.Width/2;Options.Y=fixtureArea.Top+fixtureArea.Height/2;Sync();SetVisible(true);var center=new Win32.POINT(position.X+(int)(stick.Size*scale/2),position.Y+(int)(stick.Size*scale/2));Point(0x246,101,center);Point(0x245,101,new(center.X+25,center.Y));await System.Threading.Tasks.Task.Delay(60);if(!timer.IsRunning||right&&!held)throw new InvalidOperationException("Joystick motion/hold missing");Point(0x246,102,new(center.X-15,center.Y));if(timer.IsRunning||held)throw new InvalidOperationException("Two-finger edit did not release input");int before=position.X;Point(0x245,101,new(center.X+65,center.Y));Point(0x245,102,new(center.X+25,center.Y));if(position.X==before)throw new InvalidOperationException("Joystick did not move independently");SetVisible(false);if(timer.IsRunning||held||stick.Active)throw new InvalidOperationException("Hidden joystick retains input");}
    public void Dispose(){if(disposed)return;disposed=true;shown=false;timer.Dispose();stick.Changed-=Changed;stick.Saved-=StickSaved;stick.Tap-=StickTap;Cancel();store.Changed-=Sync;mousePass.Dispose();OverlayOrder.Remove(handle);Win32.DestroyWindow(handle);UnregisterClass(cls,Win32.GetModuleHandle(null));}
}
