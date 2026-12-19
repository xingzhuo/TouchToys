using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.WindowsRuntime;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using TouchAssistant.Native;
using DrawingImage=System.Drawing.Image;
using XamlImage=Microsoft.UI.Xaml.Controls.Image;

namespace TouchAssistant.UI;

// A bounded raster of the real desktop wallpaper, with precomputed blur levels.
// Composition interpolates only opacity; no per-frame bitmap allocation or Win2D
// CanvasControl / independent D3D device. All decode/filter work runs off the UI.
internal sealed class OverviewWallpaper:Grid,IDisposable
{
    private readonly XamlImage lower=new(){IsHitTestVisible=false,Stretch=Stretch.Fill};
    private readonly XamlImage upper=new(){IsHitTestVisible=false,Stretch=Stretch.Fill};
    private WriteableBitmap[]? frames;
    private CancellationTokenSource? pending;
    private int generation,lowerIndex=-1,upperIndex=-1;
    private double progress;
    private bool disposed;
    private string loadState="initial";
    private const int Levels=4;
    private const double MaxPixels=1280d*800d;
    // Temporary pixels are strictly owned by the raster job and released after
    // upload or cancellation, rather than accumulating on the managed LOH.
    private sealed class NativePixels:SafeHandle
    {
        private readonly int count;
        internal NativePixels(int count):base(nint.Zero,true){this.count=count;SetHandle(Marshal.AllocHGlobal(checked(count*sizeof(int))));}
        public override bool IsInvalid=>handle==nint.Zero;
        internal unsafe Span<int> Pixels=>new((void*)handle,count);
        internal unsafe void CopyRow(nint source,int row,int width)=>new ReadOnlySpan<int>((void*)source,width).CopyTo(Pixels.Slice(row*width,width));
        internal void WriteTo(Stream stream){
            var bytes=MemoryMarshal.AsBytes(Pixels);
            for(int at=0;at<bytes.Length;at+=65536)stream.Write(bytes.Slice(at,Math.Min(65536,bytes.Length-at)));
        }
        protected override bool ReleaseHandle(){Marshal.FreeHGlobal(handle);return true;}
    }
    private sealed record Raster(int Width,int Height,NativePixels[] Pixels):IDisposable
    {
        public void Dispose(){foreach(var frame in Pixels)frame?.Dispose();}
    }
    internal void Check(){
        if(frames==null||frames.Length!=Levels||progress<.99||upper.Source==null)
            throw new InvalidOperationException($"Wallpaper not ready progress={progress} state={loadState} generation={generation}");
    }
    public OverviewWallpaper(){
        IsHitTestVisible=false;Children.Add(lower);Children.Add(upper);
        Unloaded+=(_,_)=>ReleaseHidden();
    }
    [ComImport,Guid("B92B56A9-8B55-4E14-9A89-0199BBB6F93B"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]interface IDesktopWallpaper{
        void SetWallpaper([MarshalAs(UnmanagedType.LPWStr)]string? id,[MarshalAs(UnmanagedType.LPWStr)]string path);
        // Native LPWSTR output is CoTaskMem-owned, not a BSTR.
        void GetWallpaper(nint id,out nint path);
        void GetMonitorDevicePathAt(uint index,out nint id);
        void GetMonitorDevicePathCount(out uint count);
        void GetMonitorRECT(nint id,out Win32.RECT rect);
        void SetBackgroundColor(uint color);void GetBackgroundColor(out uint color);void SetPosition(int position);void GetPosition(out int position);
    }
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern bool SystemParametersInfo(uint action,uint size,System.Text.StringBuilder value,uint flags);
    [DllImport("user32.dll")]static extern uint GetSysColor(int index);
    private static (string Path,int Position,uint Background) Query(Win32.RECT area){
        object? desktop=null;
        try{
            desktop=Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("C2CF3110-460E-4FC1-B9D0-8A1C0C9CC4BD"))!);
            var api=(IDesktopWallpaper)desktop!;api.GetPosition(out int position);api.GetBackgroundColor(out uint background);api.GetMonitorDevicePathCount(out uint count);
                        for(uint i=0;i<count;i++){
                nint id=0,path=0;
                try{
                    api.GetMonitorDevicePathAt(i,out id);
                    api.GetMonitorRECT(id,out var rect);
                    if(rect.Left==area.Left&&rect.Top==area.Top){
                        api.GetWallpaper(id,out path);
                        return(Marshal.PtrToStringUni(path)??"",position,background);
                    }
                }finally{if(path!=0)Marshal.FreeCoTaskMem(path);if(id!=0)Marshal.FreeCoTaskMem(id);}
            }
            return("",position,background);
        }catch(Exception error){
            Services.Diagnostics.Error(error,"Overview.WallpaperQueryFallback");
            using var key=Microsoft.Win32.Registry.CurrentUser.OpenSubKey(@"Control Panel\Desktop");
            string style=Convert.ToString(key?.GetValue("WallpaperStyle"))??"10";
            bool tiled=Convert.ToString(key?.GetValue("TileWallpaper"))=="1";
            int position=tiled?1:style switch{"0"=>0,"2"=>2,"6"=>3,"22"=>5,_=>4};
            var name=new System.Text.StringBuilder(32768);
            string path=SystemParametersInfo(0x73,(uint)name.Capacity,name,0)?name.ToString():Convert.ToString(key?.GetValue("WallPaper"))??"";
            return(path,position,GetSysColor(1));
        }finally{if(desktop!=null&&Marshal.IsComObject(desktop))Marshal.ReleaseComObject(desktop);}
    }
    public async void Refresh(Win32.RECT area){
        if(disposed)return;
        ReleaseHidden();
        int request=++generation;var cancel=new CancellationTokenSource();pending=cancel;
        using var work=Ui.EnterHostWork(()=>cancel.Cancel());if(work==null){pending=null;cancel.Dispose();return;}
        try{
            loadState="querying";
            var source=Query(area);var span=System.Windows.Forms.SystemInformation.VirtualScreen;
            double dpi=Win32.Scale(new Win32.POINT(area.Left+area.Width/2,area.Top+area.Height/2));
            loadState="filtering";
            using Raster raster=await Task.Run(()=>Render(area,span,source.Path,source.Position,source.Background,dpi,cancel.Token),cancel.Token);
            if(disposed||request!=generation||cancel.IsCancellationRequested||Ui.HostExitStarted)return;
            var output=new WriteableBitmap[Levels];
            for(int i=0;i<Levels;i++){
                if(i>0&&ReferenceEquals(raster.Pixels[i],raster.Pixels[i-1])){output[i]=output[i-1];continue;}
                var bitmap=new WriteableBitmap(raster.Width,raster.Height);
                using(var stream=bitmap.PixelBuffer.AsStream())raster.Pixels[i].WriteTo(stream);
                bitmap.Invalidate();output[i]=bitmap;
            }
            frames=output;loadState="ready";ApplyProgress();
        }catch(OperationCanceledException){ }
        catch(Exception error){loadState=error.ToString();Services.Diagnostics.Error(error,"Overview.Wallpaper");}
        finally{if(ReferenceEquals(pending,cancel))pending=null;cancel.Dispose();}
    }
    public void SetProgress(double value){
        if(disposed)return;progress=Math.Clamp(value,0,1);Opacity=progress;ApplyProgress();
    }
    private void ApplyProgress(){
        if(frames==null)return;
        double step=progress*(Levels-1);int lo=Math.Min(Levels-2,(int)step),hi=lo+1;
        if(lowerIndex!=lo){lower.Source=frames[lo];lowerIndex=lo;}
        if(upperIndex!=hi){upper.Source=frames[hi];upperIndex=hi;}
        upper.Opacity=step-lo;
    }
    internal void ReleaseHidden(){
        generation++;pending?.Cancel();pending=null;
        lower.Source=upper.Source=null;frames=null;lowerIndex=upperIndex=-1;
    }
    public void Dispose(){if(disposed)return;disposed=true;ReleaseHidden();Children.Clear();}
    internal static void CheckRasterGeometry(){
        string path=Path.Combine(AppContext.BaseDirectory,"wallpaper-layout-test.png");
        using(var bitmap=new Bitmap(20,10)){using(var g=Graphics.FromImage(bitmap))g.Clear(Color.Red);bitmap.Save(path,ImageFormat.Png);}
        try{
            var area=new Win32.RECT{Left=100,Top=0,Right=200,Bottom=60};
            var span=new Rectangle(0,0,200,60);
            for(int position=0;position<6;position++){
                using var raster=Render(area,span,path,position,0xff0000,1,CancellationToken.None);
                var pixels=raster.Pixels[0].Pixels;
                bool Red(int value)=>((value>>16)&255)>230&&(value&255)<25;
                bool Blue(int value)=>(value&255)>230&&((value>>16)&255)<25;
                if(!Red(pixels[30*100+50]))throw new InvalidOperationException("Missing center wallpaper: "+position);
                if(position is 0 or 3){if(!Blue(pixels[0]))throw new InvalidOperationException("Missing background margin: "+position);}
                else if(!Red(pixels[0]))throw new InvalidOperationException("Missing fill/tile/span: "+position);
                if(position is 1 or 2 or 4 or 5){if(!Red(raster.Pixels[Levels-1].Pixels[30*100+50]))throw new InvalidOperationException("Blur changed uniform color: "+position);}
            }
            using var blank=Render(area,span,path+".missing",4,0xff0000,1,CancellationToken.None);
            if(blank.Pixels[0].Pixels[0]!=unchecked((int)0xff0000ff))throw new InvalidOperationException("Missing solid background fallback");
            using var cancelled=new CancellationTokenSource();cancelled.Cancel();
            try{using var unused=Render(area,span,path,4,0,1,cancelled.Token);throw new InvalidOperationException("Cancelled render ran");}
            catch(OperationCanceledException){}
        }finally{File.Delete(path);}
    }
    private static Raster Render(Win32.RECT area,Rectangle span,string path,int position,uint background,double dpi,CancellationToken token){
        token.ThrowIfCancellationRequested();
        int mw=Math.Max(1,area.Width),mh=Math.Max(1,area.Height);
        double scale=Math.Min(1,Math.Sqrt(MaxPixels/((double)mw*mh)));
        int w=Math.Max(1,(int)Math.Round(mw*scale)),h=Math.Max(1,(int)Math.Round(mh*scale));
        double sx=w/(double)mw,sy=h/(double)mh;
        var result=new NativePixels[Levels];try{var pixels=result[0]=new NativePixels(w*h);bool hasImage=false;
        using(var bitmap=new Bitmap(w,h,PixelFormat.Format32bppPArgb)){
            using(var g=Graphics.FromImage(bitmap)){
                g.Clear(Color.FromArgb(255,(byte)background,(byte)(background>>8),(byte)(background>>16)));
                if(File.Exists(path)){
                    using var image=DrawingImage.FromFile(path);
                    hasImage=true;g.InterpolationMode=InterpolationMode.HighQualityBilinear;g.PixelOffsetMode=PixelOffsetMode.Half;
                    double iw=image.Width,ih=image.Height;
                    double tx=0,ty=0,tw=mw,th=mh;
                    if(position==5){tx=span.Left-area.Left;ty=span.Top-area.Top;tw=span.Width;th=span.Height;}
                                        using var attributes=new ImageAttributes();attributes.SetWrapMode(WrapMode.TileFlipXY);
                    void Draw(double x,double y,double width,double height){
                        var bounds=new RectangleF((float)(x*sx),(float)(y*sy),(float)(width*sx),(float)(height*sy));
                        g.DrawImage(image,new[]{new PointF(bounds.Left,bounds.Top),new PointF(bounds.Right,bounds.Top),new PointF(bounds.Left,bounds.Bottom)},
                            new RectangleF(0,0,(float)iw,(float)ih),GraphicsUnit.Pixel,attributes);
                    }
                    if(position==1){for(double y=0;y<mh;y+=ih){token.ThrowIfCancellationRequested();for(double x=0;x<mw;x+=iw)Draw(x,y,iw,ih);}}
                    else{
                        double ratio=position==0?1:position==3?Math.Min(tw/iw,th/ih):Math.Max(tw/iw,th/ih);
                        double dw=position==2?tw:iw*ratio,dh=position==2?th:ih*ratio;
                        Draw(tx+(tw-dw)/2,ty+(th-dh)/2,dw,dh);
                    }
                }
            }
            var data=bitmap.LockBits(new Rectangle(0,0,w,h),ImageLockMode.ReadOnly,PixelFormat.Format32bppPArgb);
            try{for(int y=0;y<h;y++)pixels.CopyRow(data.Scan0+y*data.Stride,y,w);}
            finally{bitmap.UnlockBits(data);}
        }
        
        if(!hasImage){for(int i=1;i<Levels;i++)result[i]=pixels;return new(w,h,result);}
        // Three sliding box passes approximate a Gaussian; incremental variance
        // gives a monotonic sequence at 0, 8, 16 and 24 DIPs. Hard edges clamp
        // samples rather than introducing transparent fringes.
        using var scratch=new NativePixels(w*h);double prior=0;
        for(int i=1;i<Levels;i++){
            token.ThrowIfCancellationRequested();
            double sigma=24d*i/(Levels-1)*Math.Max(.5,dpi)*Math.Sqrt(sx*sy);
            double delta=Math.Sqrt(Math.Max(0,sigma*sigma-prior*prior));prior=sigma;
            int radius=Math.Max(1,(int)Math.Round((Math.Sqrt(4*delta*delta+1)-1)/2));
            var output=result[i]=new NativePixels(w*h);var input=result[i-1];
            for(int pass=0;pass<3;pass++){Box(input.Pixels,scratch.Pixels,w,h,radius,false,token);Box(scratch.Pixels,output.Pixels,w,h,radius,true,token);input=output;}
            result[i]=output;
        }
        return new(w,h,result);
        }catch{foreach(var frame in result)frame?.Dispose();throw;}
    }
    private static void Box(ReadOnlySpan<int> source,Span<int> destination,int w,int h,int radius,bool vertical,CancellationToken token){
        int count=vertical?w:h,length=vertical?h:w,stride=vertical?w:1;
        int divisor=radius*2+1,round=divisor/2;
        for(int line=0;line<count;line++){
            if((line&31)==0)token.ThrowIfCancellationRequested();
            int start=vertical?line:line*w,b=0,g=0,r=0;
            for(int k=-radius;k<=radius;k++){
                int c=source[start+Math.Clamp(k,0,length-1)*stride];
                b+=c&255;g+=(c>>8)&255;r+=(c>>16)&255;
            }
            for(int j=0;j<length;j++){
                destination[start+j*stride]=unchecked((int)0xff000000)|((r+round)/divisor<<16)|((g+round)/divisor<<8)|(b+round)/divisor;
                int remove=source[start+Math.Clamp(j-radius,0,length-1)*stride],add=source[start+Math.Clamp(j+radius+1,0,length-1)*stride];
                b+=(add&255)-(remove&255);g+=((add>>8)&255)-((remove>>8)&255);r+=((add>>16)&255)-((remove>>16)&255);
            }
        }
    }
}