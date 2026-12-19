using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Drawing.Text;
using TouchAssistant.Models;
using TouchAssistant.Services;

namespace TouchAssistant.Native;

// Pre-0.8.37 style centre hint: a native per-pixel layered rounded surface with
// a soft GDI+ shadow. No window region, so corners stay antialiased.
internal sealed class HintWindow : IDisposable
{
    private const int Shadow=14;
    private readonly nint handle;
    private readonly string cls="TouchToys.Hint."+Guid.NewGuid().ToString("N");
    private readonly Win32.WndProc callback;
    private readonly OverlayTimer expiry,animation;
    private string text="";private string glyph="";private string iconPath="";
    private string previousText="";private string previousGlyph="";private string previousIconPath="";
    private long animationStart;private bool shown,disposed,scrolling;
    private double currentPanelWidth,targetPanelWidth,fromPanelWidth;
    private int width,height;private double scale=1;private Win32.POINT anchor;
    internal event Action? Hidden;
    internal bool IsShown=>shown;
    internal string RenderInfo=>$"text={text};glyph={glyph};iconPath={iconPath}";
    [System.Runtime.InteropServices.DllImport("user32",CharSet=System.Runtime.InteropServices.CharSet.Unicode)]private static extern bool UnregisterClass(string name,nint module);
    public HintWindow()
    {
        callback=(h,m,w,l)=>m==0x84?-1:Win32.DefWindowProc(h,m,w,l);
        var wc=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),lpszClassName=cls};Win32.RegisterClass(ref wc);
        handle=Win32.CreateWindowEx(0x080800A8,cls,"",0x80000000,0,0,1,1,0,0,wc.hInstance,0);Win32.SuppressFeedback(handle);OverlayOrder.Register(handle);
        expiry=new OverlayTimer(Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread());expiry.IsRepeating=false;expiry.Tick+=(_,_)=>Hide();
        animation=new OverlayTimer(Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread());animation.Interval=TimeSpan.FromMilliseconds(16);animation.IsRepeating=true;animation.Tick+=(_,_)=>Tick();
    }
    internal void Show(GestureAction action,Win32.POINT origin,double seconds=0,bool showIcon=false)
    {
        if(disposed)return;expiry.Stop();
        if(shown){previousText=text;previousGlyph=glyph;previousIconPath=iconPath;}else{previousText=previousGlyph=previousIconPath="";}
        text=action.Label.Length>0?action.Label:ActionNames.Describe(action);glyph=showIcon?action.Icon??"":"";iconPath=showIcon?action.IconPath??"":"";scale=Win32.Scale(origin);
        fromPanelWidth=shown?currentPanelWidth:64*scale;targetPanelWidth=Math.Max(MeasurePanelWidth(text,glyph,iconPath),previousText.Length>0?MeasurePanelWidth(previousText,previousGlyph,previousIconPath):0);
        var monitor=Win32.Monitor(origin).rcMonitor;anchor=new(monitor.Left+monitor.Width/2,monitor.Top+monitor.Height/3-(int)(24*scale));
        shown=true;animationStart=Environment.TickCount64;scrolling=true;animation.Start();Render(0);
        Win32.SetWindowPos(handle,-1,0,0,0,0,0x13);Win32.ShowWindow(handle,4);OverlayOrder.Raise(handle);
        if(seconds>0){expiry.Interval=TimeSpan.FromSeconds(seconds);expiry.Start();}
    }
    private int MeasurePanelWidth(string content,string icon,string iconPath)
    {
        int textPx=Math.Max(11,(int)Math.Round(13*scale));int iconPx=Math.Max(14,(int)Math.Round(18*scale));
        using var font=new Font("Microsoft YaHei UI",textPx,GraphicsUnit.Pixel);using var measureBitmap=new Bitmap(1,1);using var measure=Graphics.FromImage(measureBitmap);using var format=new StringFormat{FormatFlags=StringFormatFlags.NoWrap};
        return (int)Math.Ceiling(measure.MeasureString(content,font,new PointF(0,0),format).Width+(icon.Length>0||iconPath.Length>0?iconPx+10:0)+40);
    }
    private void Render(double progress)
    {
        bool dark=Dark;int textPx=Math.Max(11,(int)Math.Round(13*scale));int iconPx=Math.Max(14,(int)Math.Round(18*scale));
        using var font=new Font("Microsoft YaHei UI",textPx,GraphicsUnit.Pixel);
        using var iconFont=new Font(SystemIconFont.Default,iconPx,GraphicsUnit.Pixel);
        using var measureBitmap=new Bitmap(1,1);using var measure=Graphics.FromImage(measureBitmap);using var format=new StringFormat{Alignment=StringAlignment.Near,LineAlignment=StringAlignment.Center,FormatFlags=StringFormatFlags.NoWrap,Trimming=StringTrimming.EllipsisCharacter};
        var textSize=measure.MeasureString(text,font,new PointF(0,0),format);
        double ease=Math.Clamp(progress,0,1);ease=ease*ease*(3-2*ease);int panelWidth=(int)Math.Round(fromPanelWidth+(targetPanelWidth-fromPanelWidth)*ease);currentPanelWidth=panelWidth;int panelHeight=(int)Math.Ceiling(44*scale);int margin=(int)Math.Ceiling(Shadow*scale);width=panelWidth+margin*2;height=panelHeight+margin*2;
        using var bitmap=new Bitmap(width,height,PixelFormat.Format32bppPArgb);using(var g=Graphics.FromImage(bitmap)){
            g.SmoothingMode=SmoothingMode.AntiAlias;g.TextRenderingHint=TextRenderingHint.AntiAliasGridFit;g.Clear(Color.Transparent);
            var panel=new RectangleF(margin,margin,panelWidth,panelHeight);float radius=panelHeight/2f;
            for(int i=8;i>=1;i--){float grow=margin*i/8f;using var path=Round(new RectangleF(margin-grow,margin-grow,panelWidth+grow*2,panelHeight+grow*2),radius+grow);using var brush=new SolidBrush(Color.FromArgb(4,0,0,0));g.FillPath(brush,path);}
            using(var path=Round(panel,radius)){using var fill=new SolidBrush(dark?Color.FromArgb(255,28,28,32):Color.FromArgb(255,224,224,228));g.FillPath(fill,path);using var line=new Pen(dark?Color.FromArgb(70,255,255,255):Color.FromArgb(60,0,0,0),1);g.DrawPath(line,path);}
            float centerY=margin+panelHeight/2f+(float)scale,drop=30*(float)scale;
            if(previousText.Length>0)DrawContent(g,previousText,previousGlyph,previousIconPath,centerY-drop*(float)progress,255-(int)Math.Round(255*progress),panelWidth,margin,iconPx,font,iconFont,format,dark);
            DrawContent(g,text,glyph,iconPath,centerY+drop*(1-(float)progress),(int)Math.Round(255*progress),panelWidth,margin,iconPx,font,iconFont,format,dark);
        }
        LayeredFrame.Present(handle,bitmap,new Win32.POINT(anchor.X-width/2,anchor.Y-margin));
    }
    private static void DrawContent(Graphics g,string content,string icon,string iconPath,float centerY,int alpha,int panelWidth,int margin,int iconPx,Font font,Font iconFont,StringFormat format,bool dark)
    {
        if(string.IsNullOrEmpty(content)||alpha<=0)return;var ink=dark?Color.FromArgb(alpha,255,255,255):Color.FromArgb(alpha,24,24,26);using var brush=new SolidBrush(ink);using var measureBitmap=new Bitmap(1,1);using var measure=Graphics.FromImage(measureBitmap);var size=measure.MeasureString(content,font,new PointF(0,0),format);float x=margin+20;
        if(iconPath.Length>0){try{using var image=Image.FromFile(iconPath);g.DrawImage(image,x,centerY-iconPx/2f,iconPx,iconPx);x+=iconPx+10;}catch{}}
        else if(icon.Length>0){g.DrawString(icon,iconFont,brush,new RectangleF(x,centerY-iconPx/2f,iconPx+4,iconPx),format);x+=iconPx+10;}
        g.DrawString(content,font,brush,new RectangleF(x,centerY-Math.Max(1,size.Height)/2f,panelWidth-(x-margin)-10,Math.Max(1,size.Height)),format);
    }
    private void Tick(){if(disposed||!scrolling||!shown)return;double t=Math.Clamp((Environment.TickCount64-animationStart)/280d,0,1),ease=t*t*(3-2*t);Render(ease);if(t>=1){scrolling=false;previousText=previousGlyph=previousIconPath="";animation.Stop();Render(1);}}
    private static GraphicsPath Round(RectangleF r,float radius){var p=new GraphicsPath();float d=Math.Min(radius*2,Math.Min(r.Width,r.Height));p.AddArc(r.Left,r.Top,d,d,180,90);p.AddArc(r.Right-d,r.Top,d,d,270,90);p.AddArc(r.Right-d,r.Bottom-d,d,d,0,90);p.AddArc(r.Left,r.Bottom-d,d,d,90,90);p.CloseFigure();return p;}
    private static bool Dark{get{if(Environment.GetEnvironmentVariable("TOUCHTOYS_HINT_DARK")=="1")return true;try{using var key=Microsoft.Win32.Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize");return Convert.ToInt32(key?.GetValue("SystemUsesLightTheme",1))==0;}catch{return false;}}}
    internal void Hide(){if(disposed)return;expiry.Stop();animation.Stop();scrolling=false;previousText=previousGlyph=previousIconPath="";bool was=shown;shown=false;Win32.ShowWindow(handle,0);if(was)Hidden?.Invoke();}
    public void Dispose(){if(disposed)return;disposed=true;expiry.Dispose();animation.Dispose();shown=scrolling=false;Hidden=null;Win32.ShowWindow(handle,0);OverlayOrder.Remove(handle);Win32.DestroyWindow(handle);UnregisterClass(cls,Win32.GetModuleHandle(null));}
}