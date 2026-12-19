using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using TouchAssistant.Core;

namespace TouchAssistant.Native;

// Layered shadow behind the acrylic panel. The bitmap is cached and only the
// global alpha changes during a reveal, so fading both surfaces together stays cheap.
internal sealed class PanelShadow : IDisposable
{
    private const int BaseMargin=14;
    private readonly nint handle;
    private readonly string cls="TouchToys.PanelShadow."+Guid.NewGuid().ToString("N");
    private readonly Win32.WndProc callback;
    private bool disposed;
    private nint hBitmap,memDc,screenDc;
    private int margin,width,height,x,y;
    private ShadowRasterKey? raster;
    private VisualFrameGate<ShadowRasterKey> frame;
    private double opacity=1;
#if DEBUG
    internal static bool? DebugCompactRasterOverride {get;set;}
#endif
    private CompactShadow? compact;
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern bool UnregisterClass(string name,nint module);
    public PanelShadow(bool compactRaster=false)
    {
        callback=(h,m,w,l)=>m==0x84?-1:Win32.DefWindowProc(h,m,w,l);
        var wc=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),lpszClassName=cls};Win32.RegisterClass(ref wc);
        handle=Win32.CreateWindowEx(0x080800A8,cls,"",0x80000000,0,0,1,1,0,0,wc.hInstance,0);Win32.SuppressFeedback(handle);
        screenDc=Win32.GetDC(0);
#if DEBUG
        if(compactRaster&&DebugCompactRasterOverride.HasValue)compactRaster=DebugCompactRasterOverride.Value;
#endif
        if(compactRaster)compact=new CompactShadow(handle,cls,screenDc);
    }
    public void Show(int panelX,int panelY,int panelWidth,int panelHeight,double scale,double radius=16)
    {
        if(disposed)return;
        if(compact!=null){
            if(compact.Show(panelX,panelY,panelWidth,panelHeight,scale,radius))return;
            compact.Dispose();compact=null;
        }
        if(!Prepare(panelX,panelY,panelWidth,panelHeight,scale,radius)){Hide();return;}
        if(!Win32.SetWindowPos(handle,-1,x-margin,y-margin,width,height,0x50))frame.Invalidate();
        Win32.ShowWindow(handle,4);
    }
    // Preparation also permits exercising the real GDI path with a hidden
    // HWND. Same-sized reopen retains only the existing selected HBITMAP.
    internal bool Prepare(int panelX,int panelY,int panelWidth,int panelHeight,double scale,double radius)
    {
        if(compact!=null)return !disposed&&compact.Prepare(panelX,panelY,panelWidth,panelHeight,scale,radius);
        if(disposed||handle==0||screenDc==0||panelWidth<=0||panelHeight<=0||!double.IsFinite(scale)||scale<=0||!double.IsFinite(radius))return false;
        var key=new ShadowRasterKey(panelWidth,panelHeight,scale,radius);
        if(raster!=key||memDc==0){
            margin=(int)Math.Ceiling(BaseMargin*scale);width=panelWidth+margin*2;height=panelHeight+margin*2;
            if(!Build(key))return false;
        }
        x=panelX;y=panelY;opacity=0;frame.Invalidate();
        return Present();
    }
    public bool SetFrame(int panelX,int panelY,double value){
        if(compact!=null)return !disposed&&compact.SetFrame(panelX,panelY,value);
        if(disposed)return false;x=panelX;y=panelY;opacity=Math.Clamp(value,0,1);return Present();
    }
    public void Hide(){
        if(compact!=null){if(!disposed)compact.Hide();return;}
        if(!disposed){Win32.ShowWindow(handle,0);frame.Invalidate();}
    }
    internal double Opacity=>compact?.Opacity??opacity;
#if DEBUG
    internal static Action<string>? DebugMemorySample { get; set; }
#endif
    [System.Diagnostics.Conditional("DEBUG")]
    private static void TraceRaster(string stage){
#if DEBUG
        DebugMemorySample?.Invoke(stage);
#endif
    }
    private bool Build(ShadowRasterKey key)
    {
        ReleaseSurface();
        // Render into the final premultiplied BGRA DIB instead of allocating a separate
        // GDI+ image and making a second full-size copy with GetHbitmap.
        TraceRaster("shadow before direct allocation");var info=Info(width,height);
        var dib=CreateDIBSection(screenDc,ref info,0,out nint pixels,0,0);
        TraceRaster("shadow direct destination allocated");if(dib==0||pixels==0){if(dib!=0)Win32.DeleteObject(dib);return false;}
        try{
            using(var bitmap=new Bitmap(width,height,checked(width*4),PixelFormat.Format32bppPArgb,pixels))
                DrawRaster(bitmap,key,margin);
            TraceRaster("shadow direct destination rendered");
#if DEBUG
            if(VerifyRasterParity)VerifyRaster(pixels,key,margin,width,height,screenDc);
#endif
        }catch{Win32.DeleteObject(dib);throw;}
        hBitmap=dib;
        memDc=Win32.CreateCompatibleDC(screenDc);
        if(memDc==0){ReleaseSurface();return false;}
        var old=Win32.SelectObject(memDc,hBitmap);
        if(old==0||old==(nint)(-1)){ReleaseSurface();return false;}
        raster=key;
        return true;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct DibInfo{
        public uint Size;public int Width,Height;public ushort Planes,BitCount;
        public uint Compression,SizeImage;public int XPelsPerMeter,YPelsPerMeter;
        public uint ClrUsed,ClrImportant,Colors;
    }
    private static DibInfo Info(int width,int height)=>new(){Size=40,Width=width,Height=-height,Planes=1,BitCount=32};
    [DllImport("gdi32")]private static extern nint CreateDIBSection(nint dc,ref DibInfo info,uint usage,out nint bits,nint section,uint offset);
    private static void DrawRaster(Bitmap bitmap,ShadowRasterKey key,int margin,int offsetX=0,int offsetY=0){
        int panelWidth=key.Width,panelHeight=key.Height;double scale=key.Scale;
        using(var g=Graphics.FromImage(bitmap)){
            g.SmoothingMode=SmoothingMode.AntiAlias;g.Clear(Color.Transparent);if(offsetX!=0||offsetY!=0)g.TranslateTransform(-offsetX,-offsetY);
            int layers=6;float baseRadius=(float)(key.Radius*scale);
            for(int layer=layers;layer>=1;layer--){
                float grow=margin*layer/(float)layers;var rect=new RectangleF(margin-grow,margin-grow,panelWidth+grow*2,panelHeight+grow*2);float radius=baseRadius+grow;
                using var path=Rounded(rect,radius);using var brush=new SolidBrush(Color.FromArgb(2,0,0,0));g.FillPath(brush,path);
            }
            var panelRect=new RectangleF(margin,margin,panelWidth,panelHeight);using var cutout=Rounded(panelRect,baseRadius);
            g.CompositingMode=CompositingMode.SourceCopy;using var clear=new SolidBrush(Color.Transparent);g.FillPath(clear,cutout);
        }
    }
    private static Rectangle[] CompactLayout(ShadowRasterKey key,int margin,int width,int height){
        // The top and bottom bands include the entire rounded corner. In the
        // straight middle, only the side margins plus two AA pixels are needed.
        int band=Math.Min(height/2,margin+(int)Math.Ceiling(Math.Max(0,key.Radius*key.Scale))+2);
        int side=Math.Min(width/2,margin+2);
        if(width<=side*2||height<=band*2)return new[]{new Rectangle(0,0,width,height)};
        return new[]{new Rectangle(0,0,width,band),new Rectangle(0,height-band,width,band),
            new Rectangle(0,band,side,height-band*2),new Rectangle(width-side,band,side,height-band*2)};
    }
#if DEBUG
    private static byte[] ReadRaster(Bitmap bitmap){
        var result=new byte[checked(bitmap.Width*bitmap.Height*4)];
        var data=bitmap.LockBits(new Rectangle(0,0,bitmap.Width,bitmap.Height),ImageLockMode.ReadOnly,PixelFormat.Format32bppPArgb);
        try{for(int y=0;y<bitmap.Height;y++)Marshal.Copy(data.Scan0+y*data.Stride,result,y*bitmap.Width*4,bitmap.Width*4);}
        finally{bitmap.UnlockBits(data);}
        return result;
    }
    internal static object CheckCompactRasters(){
        var rows=new System.Collections.Generic.List<object>();
        foreach(var key in new[]{new ShadowRasterKey(640,660,1,16),new ShadowRasterKey(800,825,1.25,40),
            new ShadowRasterKey(960,990,1.5,8),new ShadowRasterKey(360,260,1,0),new ShadowRasterKey(1440,1000,2,24),
            new ShadowRasterKey(1080,1440,1.75,64),new ShadowRasterKey(1920,1080,2,8),new ShadowRasterKey(120,120,1,60),
            new ShadowRasterKey(650,820,1.25,8.5),new ShadowRasterKey(900,1000,1.1,10.75)}){
            int m=(int)Math.Ceiling(BaseMargin*key.Scale),w=key.Width+m*2,h=key.Height+m*2;
            using var original=new Bitmap(w,h,PixelFormat.Format32bppPArgb);DrawRaster(original,key,m);
            byte[] expected=ReadRaster(original),composed=new byte[expected.Length];
            long compactBytes=0;var layout=CompactLayout(key,m,w,h);
            foreach(var tile in layout){
                using var part=new Bitmap(tile.Width,tile.Height,PixelFormat.Format32bppPArgb);
                DrawRaster(part,key,m,tile.X,tile.Y);byte[] pixels=ReadRaster(part);
                compactBytes+=pixels.Length;
                for(int y=0;y<tile.Height;y++)Buffer.BlockCopy(pixels,y*tile.Width*4,composed,((tile.Y+y)*w+tile.X)*4,tile.Width*4);
            }
            int diff=0,maxDiff=0;for(int i=0;i<expected.Length;i++)if(expected[i]!=composed[i]){diff++;maxDiff=Math.Max(maxDiff,Math.Abs(expected[i]-composed[i]));}
            rows.Add(new{key.Width,key.Height,key.Scale,key.Radius,FullBytes=expected.Length,CompactBytes=compactBytes,Parts=layout.Length,MismatchedBytes=diff,MaxDifference=maxDiff});
        }
        return rows;
    }
#endif
    // Same raster and opacity in nonoverlapping bands, without the transparent interior.
    private sealed class CompactShadow : IDisposable
    {
        private sealed class Tile(Rectangle bounds,nint window){
            internal Rectangle Bounds=bounds;internal nint Window=window,Bitmap,DC;
        }
        private readonly nint first,screen;
        private readonly string windowClass;
        private readonly System.Collections.Generic.List<Tile> tiles=new();
        private ShadowRasterKey? raster;
        private VisualFrameGate<ShadowRasterKey> frame;
        private int margin,x,y;
        internal double Opacity{get;private set;}=1;
        internal CompactShadow(nint first,string windowClass,nint screen){this.first=first;this.windowClass=windowClass;this.screen=screen;}
        private bool Build(ShadowRasterKey key){
            Release();
            int m=(int)Math.Ceiling(BaseMargin*key.Scale);
            int w=key.Width+m*2,h=key.Height+m*2;
            try{
                foreach(var bounds in CompactLayout(key,m,w,h)){
                    nint hwnd=tiles.Count==0?first:Win32.CreateWindowEx(0x080800A8,windowClass,"",0x80000000,0,0,1,1,0,0,Win32.GetModuleHandle(null),0);
                    if(hwnd==0){Release();return false;}
                    if(hwnd!=first)Win32.SuppressFeedback(hwnd);
                    var tile=new Tile(bounds,hwnd);tiles.Add(tile);
                    var info=Info(bounds.Width,bounds.Height);
                    tile.Bitmap=CreateDIBSection(screen,ref info,0,out var bits,0,0);
                    if(tile.Bitmap==0||bits==0){Release();return false;}
                    using(var bitmap=new Bitmap(bounds.Width,bounds.Height,bounds.Width*4,PixelFormat.Format32bppPArgb,bits))
                        DrawRaster(bitmap,key,m,bounds.X,bounds.Y);
                    tile.DC=Win32.CreateCompatibleDC(screen);
                    if(tile.DC==0){Release();return false;}
                    var old=Win32.SelectObject(tile.DC,tile.Bitmap);if(old==0||old==(nint)(-1)){Release();return false;}
                }
                margin=m;raster=key;return true;
            }catch{Release();throw;}
        }
        internal bool Prepare(int panelX,int panelY,int panelWidth,int panelHeight,double scale,double radius){
            if(first==0||screen==0||panelWidth<=0||panelHeight<=0||!double.IsFinite(scale)||scale<=0||!double.IsFinite(radius))return false;
            var key=new ShadowRasterKey(panelWidth,panelHeight,scale,radius);
            if(raster!=key||tiles.Count==0){TraceRaster("compact before allocation");if(!Build(key))return false;TraceRaster("compact rendered");}
            x=panelX;y=panelY;Opacity=0;frame.Invalidate();return Present();
        }
        internal bool Show(int panelX,int panelY,int panelWidth,int panelHeight,double scale,double radius){
            if(!Prepare(panelX,panelY,panelWidth,panelHeight,scale,radius)){Hide();return false;}
            foreach(var tile in tiles){
                var r=tile.Bounds;
                if(!Win32.SetWindowPos(tile.Window,-1,x-margin+r.X,y-margin+r.Y,r.Width,r.Height,0x50)){Hide();return false;}
                Win32.ShowWindow(tile.Window,4);
            }
            return true;
        }
        internal bool SetFrame(int panelX,int panelY,double value){x=panelX;y=panelY;Opacity=Math.Clamp(value,0,1);return Present();}
        private bool Present(){
            if(raster is not {} key||tiles.Count==0)return false;
            int left=x-margin,top=y-margin;byte alpha=(byte)Math.Round(Opacity*255);
            var plan=frame.Plan(key,left,top,alpha);
            if(plan==VisualFramePlan.Skip)return true;
            if(plan==VisualFramePlan.Move){
                bool moved=MoveTiles(left,top);
                if(moved){frame.Presented(key,left,top,alpha);return true;}
            }
            bool ok=true;
            foreach(var tile in tiles){
                var r=tile.Bounds;var origin=new Win32.POINT(left+r.X,top+r.Y);var size=new Win32.SIZE(r.Width,r.Height);var zero=new Win32.POINT();
                var blend=new Win32.BLENDFUNCTION{SourceConstantAlpha=alpha,AlphaFormat=1};
                ok&=Win32.UpdateLayeredWindow(tile.Window,screen,ref origin,ref size,tile.DC,ref zero,0,ref blend,2);
            }
            if(ok)frame.Presented(key,left,top,alpha);else frame.Invalidate();
            return ok;
        }
        [DllImport("user32")]private static extern nint BeginDeferWindowPos(int count);
        [DllImport("user32")]private static extern nint DeferWindowPos(nint batch,nint hwnd,nint after,int x,int y,int w,int h,uint flags);
        [DllImport("user32")]private static extern bool EndDeferWindowPos(nint batch);

        private bool MoveTiles(int left,int top){
            if(tiles.Count==1){var t=tiles[0];return Win32.SetWindowPos(t.Window,0,left+t.Bounds.X,top+t.Bounds.Y,0,0,0x15);}
            var batch=BeginDeferWindowPos(tiles.Count);
            foreach(var tile in tiles){
                if(batch==0)return false;
                batch=DeferWindowPos(batch,tile.Window,0,left+tile.Bounds.X,top+tile.Bounds.Y,0,0,0x15);
            }
            return batch!=0&&EndDeferWindowPos(batch);
        }
#if DEBUG
        [DllImport("user32")]private static extern nint GetWindow(nint hwnd,uint command);
        internal void CheckPlacement(nint panel,bool visible){
            var remaining=new System.Collections.Generic.HashSet<nint>();
            foreach(var tile in tiles){
                var r=tile.Bounds;
                if(!Win32.GetWindowRect(tile.Window,out var actual)||actual.Left!=x-margin+r.X||actual.Top!=y-margin+r.Y||actual.Width!=r.Width||actual.Height!=r.Height||Win32.IsWindowVisible(tile.Window)!=visible)
                    throw new InvalidOperationException("Compact shadow tile geometry or visibility mismatch");
                remaining.Add(tile.Window);
            }
            if(tiles.Count==0)throw new InvalidOperationException("Missing compact shadow tiles");
            if(panel==0||!visible)return;
            for(var next=GetWindow(panel,2);next!=0&&remaining.Count!=0;next=GetWindow(next,2))remaining.Remove(next);
            if(remaining.Count!=0)throw new InvalidOperationException("Compact shadow tile is not behind panel");
        }
#endif
        internal void Hide(){foreach(var tile in tiles)Win32.ShowWindow(tile.Window,0);frame.Invalidate();}
        private void Release(){
            Hide();
            foreach(var tile in tiles){
                if(tile.DC!=0)Win32.DeleteDC(tile.DC);
                if(tile.Bitmap!=0)Win32.DeleteObject(tile.Bitmap);
                if(tile.Window!=first)Win32.DestroyWindow(tile.Window);
            }
            tiles.Clear();raster=null;frame.Invalidate();
        }
        public void Dispose()=>Release();
    }
#if DEBUG
    internal void CheckCompactPlacement(nint panel,bool visible)=>compact?.CheckPlacement(panel,visible);
    internal static object CheckCompactTiming(){
        var process=System.Diagnostics.Process.GetCurrentProcess();
        var rows=new System.Collections.Generic.List<object>();
        try{
            foreach(bool compactMode in new[]{false,true,false,true}){
                using var shadow=new PanelShadow(compactMode);
                if(!shadow.Prepare(100,100,1440,1000,2,24))throw new InvalidOperationException("Shadow timing prepare failed");
                var watch=System.Diagnostics.Stopwatch.StartNew();
                for(int i=0;i<180;i++)if(!shadow.SetFrame(100,100,(i%60)/59d))throw new InvalidOperationException("Shadow fade failed");
                var fade=watch.Elapsed.TotalMilliseconds;watch.Restart();
                for(int i=0;i<180;i++)if(!shadow.SetFrame(100+i,100,1))throw new InvalidOperationException("Shadow move failed");
                rows.Add(new{Compact=compactMode,FadeMs=fade,MoveMs=watch.Elapsed.TotalMilliseconds});
                shadow.CheckCompactPlacement(0,false);
                shadow.Hide();
                if(compactMode){if(!shadow.Prepare(40,60,120,120,1,60))throw new InvalidOperationException("Small shadow fallback failed");shadow.CheckCompactPlacement(0,false);}
            }
        }finally{process.Dispose();}
        return rows;
    }
    private static bool VerifyRasterParity;
    [DllImport("gdi32")]private static extern int GetDIBits(nint dc,nint bitmap,uint start,uint lines,nint bits,ref DibInfo info,uint usage);
    private static void VerifyRaster(nint pixels,ShadowRasterKey key,int margin,int width,int height,nint dc){
        using var original=new Bitmap(width,height,PixelFormat.Format32bppPArgb);
        DrawRaster(original,key,margin);
        nint reference=original.GetHbitmap(Color.FromArgb(0));
        if(reference==0)throw new InvalidOperationException("Reference HBITMAP unavailable");
        var expected=new byte[checked(width*height*4)];var actual=new byte[expected.Length];
        var pinned=GCHandle.Alloc(expected,GCHandleType.Pinned);
        try{
            // Render into the final premultiplied BGRA DIB instead of allocating a separate
        // GDI+ image and making a second full-size copy with GetHbitmap.
        TraceRaster("shadow before direct allocation");var info=Info(width,height);
            if(GetDIBits(dc,reference,0,(uint)height,pinned.AddrOfPinnedObject(),ref info,0)!=height)
                throw new InvalidOperationException("Reading reference shadow failed");
            Marshal.Copy(pixels,actual,0,actual.Length);
            int mismatch=0;for(int i=0;i<expected.Length;i++)if(expected[i]!=actual[i])mismatch++;
            if(mismatch!=0)throw new InvalidOperationException($"Shadow raster mismatch {mismatch}/{expected.Length}, size={width}x{height}");
        }finally{pinned.Free();Win32.DeleteObject(reference);}
    }
    internal static void CheckDibRasters(){
        VerifyRasterParity=true;
        try{
            using var shadow=new PanelShadow();
            foreach(var key in new[]{new ShadowRasterKey(640,660,1,16),new ShadowRasterKey(800,825,1.25,40),new ShadowRasterKey(960,990,1.5,8),new ShadowRasterKey(360,260,1,0),new ShadowRasterKey(1440,1000,2,24)})
                if(!shadow.Prepare(0,0,key.Width,key.Height,key.Scale,key.Radius))throw new InvalidOperationException("DIB shadow preparation failed");
        }finally{VerifyRasterParity=false;}
    }
#endif
    private static GraphicsPath Rounded(RectangleF r,float radius)
    {
        var path=new GraphicsPath();if(radius<=0){path.AddRectangle(r);return path;}path.AddArc(r.Left,r.Top,radius*2,radius*2,180,90);path.AddArc(r.Right-radius*2,r.Top,radius*2,radius*2,270,90);path.AddArc(r.Right-radius*2,r.Bottom-radius*2,radius*2,radius*2,0,90);path.AddArc(r.Left,r.Bottom-radius*2,radius*2,radius*2,90,90);path.CloseFigure();return path;
    }
    private bool Present()
    {
        if(memDc==0||raster is not {} key)return false;
        var origin=new Win32.POINT(x-margin,y-margin);
        byte alpha=(byte)Math.Round(opacity*255);
        var plan=frame.Plan(key,origin.X,origin.Y,alpha);
        if(plan==VisualFramePlan.Skip)return true;
        if(plan==VisualFramePlan.Move&&Win32.SetWindowPos(handle,0,origin.X,origin.Y,0,0,0x15)){
            frame.Presented(key,origin.X,origin.Y,alpha);return true;
        }
        var size=new Win32.SIZE(width,height);var zero=new Win32.POINT();
        var blend=new Win32.BLENDFUNCTION{SourceConstantAlpha=alpha,AlphaFormat=1};
        bool ok=Win32.UpdateLayeredWindow(handle,screenDc,ref origin,ref size,memDc,ref zero,0,ref blend,2);
        if(ok)frame.Presented(key,origin.X,origin.Y,alpha);else frame.Invalidate();
        return ok;
    }
    private void ReleaseSurface(){frame.Invalidate();raster=null;if(memDc!=0){Win32.DeleteDC(memDc);memDc=0;}if(hBitmap!=0){Win32.DeleteObject(hBitmap);hBitmap=0;}}
    public void Dispose(){if(disposed)return;disposed=true;
        compact?.Dispose();
        ReleaseSurface();if(screenDc!=0){Win32.ReleaseDC(0,screenDc);screenDc=0;}Win32.DestroyWindow(handle);UnregisterClass(cls,Win32.GetModuleHandle(null));}
}