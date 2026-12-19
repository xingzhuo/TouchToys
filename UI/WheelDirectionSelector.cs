using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices.WindowsRuntime;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;
using TouchAssistant.Services;
using TouchAssistant.Models;
using TouchAssistant.Native;
namespace TouchAssistant.UI;
internal sealed class WheelDirectionSelector:UserControl
{
    private readonly Func<System.Collections.Generic.List<GestureAction>> actions;private readonly SettingsStore store;private readonly Action<int> selected;private int index;private bool queued,attached;private readonly Microsoft.UI.Xaml.Controls.Image view=new(){Width=280,Height=280};private readonly Bitmap?[] icons=new Bitmap?[8];private string iconStamp="";private XamlRoot? observedRoot;private double renderedScale;
    public WheelDirectionSelector(SettingsStore store,Action<int> selected,Func<System.Collections.Generic.List<GestureAction>>? actions=null){this.actions=actions??(()=>store.Value.Gestures);this.store=store;this.selected=selected;Content=view;Width=Height=280;HorizontalAlignment=HorizontalAlignment.Center;IsTabStop=true;Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(this,Localization.T("环形菜单预览，左右方向键选择扇面"));KeyDown+=(_,e)=>{if(e.Key==Windows.System.VirtualKey.Left){Select((index+7)%8);e.Handled=true;}else if(e.Key==Windows.System.VirtualKey.Right){Select((index+1)%8);e.Handled=true;}};
        Tapped+=(_,e)=>{var p=e.GetPosition(this);double x=p.X-140,y=p.Y-140,r=Math.Sqrt(x*x+y*y);if(r<60||r>138)return;Select(((int)Math.Floor((Math.Atan2(y,x)*180/Math.PI+112.5+360)%360/45))%8);e.Handled=true;};
        Loaded+=(_,_)=>{if(!attached){attached=true;store.Changed+=Queue;AccentTheme.Changed+=Queue;observedRoot=XamlRoot;if(observedRoot!=null)observedRoot.Changed+=RootChanged;}Queue();};Unloaded+=(_,_)=>{attached=false;if(observedRoot!=null)observedRoot.Changed-=RootChanged;observedRoot=null;store.Changed-=Queue;AccentTheme.Changed-=Queue;foreach(var icon in icons)icon?.Dispose();Array.Clear(icons);iconStamp="";};Select(0);
    }
    private void RootChanged(XamlRoot sender,XamlRootChangedEventArgs args){if(Math.Abs(sender.RasterizationScale-renderedScale)>.001)Queue();}
    internal void Select(int value){index=value;selected(value);Queue();}
    private void Queue(){if(queued)return;queued=true;DispatcherQueue.TryEnqueue(()=>{queued=false;if(!attached)return;Render();});}
    private void Render(){try{string stamp=string.Join("|",actions().ConvertAll(a=>a.IconPath));if(stamp!=iconStamp){iconStamp=stamp;for(int i=0;i<8;i++){icons[i]?.Dispose();icons[i]=null;try{var path=actions()[i].IconPath;if(File.Exists(path)){using var source=System.Drawing.Image.FromFile(path);if(source.Width<=512&&source.Height<=512)icons[i]=new Bitmap(source);}}catch{}}}
        renderedScale=XamlRoot?.RasterizationScale??1;int pixels=(int)Math.Ceiling(280*renderedScale);using var bitmap=new Bitmap(pixels,pixels,PixelFormat.Format32bppPArgb);using(var g=Graphics.FromImage(bitmap)){g.SmoothingMode=SmoothingMode.AntiAlias;g.ScaleTransform((float)(pixels/280d),(float)(pixels/280d));g.TranslateTransform(140,140);g.ScaleTransform(1.25f,1.25f);WheelDrawing.Draw(g,actions(),icons,index);if(!store.Value.WheelMask){using var outer=new SolidBrush(Color.FromArgb(42,47,56));g.FillEllipse(outer,-29,-29,58,58);}using var disk=new SolidBrush(Color.FromArgb(205,207,211));g.FillEllipse(disk,-25,-25,50,50);}
        var result=new WriteableBitmap(pixels,pixels);var data=bitmap.LockBits(new Rectangle(0,0,pixels,pixels),ImageLockMode.ReadOnly,PixelFormat.Format32bppPArgb);try{byte[] bytes=new byte[pixels*pixels*4];System.Runtime.InteropServices.Marshal.Copy(data.Scan0,bytes,0,bytes.Length);using var stream=result.PixelBuffer.AsStream();stream.Write(bytes,0,bytes.Length);}finally{bitmap.UnlockBits(data);}view.Source=result;
    }catch(Exception error){Diagnostics.Error(error,"Settings.WheelPreview");}}
}
