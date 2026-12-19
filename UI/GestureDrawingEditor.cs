using System;
using System.Collections.Generic;
using System.Linq;
using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;
using TouchAssistant.Models;
using TouchAssistant.Core;
namespace TouchAssistant.UI;

internal sealed class GestureDrawingEditor : StackPanel
{
    internal Func<string>? InspectRecording;
    public GestureDrawingEditor(MultiTouchBinding binding,SettingsStore store)
    {
        Spacing=8;
        if(binding.Fingers is 3 or 4){Children.Add(Ui.Text("Windows 会优先处理三指、四指触摸手势。若绘制时出现桌面或任务视图，请先在 Windows 触摸设置中关闭“三指和四指触摸手势”，或用鼠标绘制模板。",12));Children.Add(Ui.Button("打开 Windows 触摸设置",()=>{try{Services.SystemControl.Launch("ms-settings:devices-touch");}catch(Exception error){Services.Diagnostics.Error(error,"Gestures.SystemSettings");App.CurrentApp.Report(error.Message);}}));}
        var canvas=new Canvas{Height=320,HorizontalAlignment=HorizontalAlignment.Stretch,Background=new SolidColorBrush(Colors.Transparent),ManipulationMode=Microsoft.UI.Xaml.Input.ManipulationModes.None};
        var canvasHost=new Grid{HorizontalAlignment=HorizontalAlignment.Stretch};canvasHost.Children.Add(canvas);
        var grip=new Grid{Width=22,Height=22,HorizontalAlignment=HorizontalAlignment.Right,VerticalAlignment=VerticalAlignment.Bottom,Background=new SolidColorBrush(Colors.Transparent)};
        grip.Children.Add(new TextBlock{Text="◢",FontSize=15,Foreground=new SolidColorBrush(Colors.Gray),HorizontalAlignment=HorizontalAlignment.Right,VerticalAlignment=VerticalAlignment.Bottom,IsHitTestVisible=false});
        var gripDrag=new Thumb{Width=22,Height=22,Background=new SolidColorBrush(Colors.Transparent)};
        gripDrag.DragDelta+=(_,e)=>{var next=Math.Clamp(canvas.Height+e.VerticalChange,220,720);if(Math.Abs(next-canvas.Height)>.5)canvas.Height=next;};
        grip.Children.Add(gripDrag);canvasHost.Children.Add(grip);
        Children.Add(new Border{Child=canvasHost,BorderBrush=new SolidColorBrush(Colors.Gray),BorderThickness=new Thickness(1)});
        Children.Add(Ui.Description("拖动右下角 ◢ 可放大或缩小绘制区域。",12));
        var line=new Polyline{Stroke=new SolidColorBrush(Colors.DodgerBlue),StrokeThickness=3,IsHitTestVisible=false};canvas.Children.Add(line);
        var recording=new ShapeRecording();var draft=recording.Path;var status=Ui.Text(binding.Points.Count>1||binding.Paths.Count>0?"已保存形状；重新绘制后点击保存。":Services.Localization.T("用 {0} 指同时绘制，或用鼠标绘制中心轨迹。",binding.Fingers),12);Children.Add(status);
        int downs=0,moves=0,ups=0,cancels=0;InspectRecording=()=> $"Down={downs}, Move={moves}, Up={ups}, Cancel={cancels}, Active={recording.Active}, Complete={recording.Complete}, Points={draft.Count}, Status={status.Text}";
        canvas.SizeChanged+=(_,_)=>canvas.Clip=new RectangleGeometry{Rect=new Windows.Foundation.Rect(0,0,canvas.ActualWidth,canvas.ActualHeight)};
        canvas.Loaded+=(_,_)=>{if(binding.Paths.Count>0){uint id=1;foreach(var stroke in binding.Paths)recording.Paths[id++]=new(stroke);Redraw();return;}if(binding.Points.Count<2||draft.Count>0)return;line.Points.Clear();var normalized=ShapeGesture.Normalize(binding.Points);if(normalized.Count==0)return;double cx=(normalized.Min(p=>p.X)+normalized.Max(p=>p.X))/2,cy=(normalized.Min(p=>p.Y)+normalized.Max(p=>p.Y))/2;foreach(var p in normalized)line.Points.Add(new Windows.Foundation.Point(canvas.ActualWidth/2+(p.X-cx)*150,canvas.ActualHeight/2+(p.Y-cy)*150));};
        void Redraw(){canvas.Children.Clear();int index=0;var colors=new[]{Colors.DodgerBlue,Colors.OrangeRed,Colors.MediumSeaGreen,Colors.MediumPurple,Colors.Goldenrod};foreach(var stroke in recording.Paths.Values){var brush=new SolidColorBrush(colors[index++%colors.Length]);var trace=new Polyline{Stroke=brush,StrokeThickness=3,IsHitTestVisible=false};foreach(var p in stroke)trace.Points.Add(new(p.X,p.Y));canvas.Children.Add(trace);if(stroke.Count>0){var dot=new Ellipse{Width=8,Height=8,Fill=brush,IsHitTestVisible=false};Canvas.SetLeft(dot,stroke[^1].X-4);Canvas.SetTop(dot,stroke[^1].Y-4);canvas.Children.Add(dot);}}}
        canvas.PointerPressed+=(_,e)=>{canvas.CancelDirectManipulations();downs++;var p=e.GetCurrentPoint(canvas).Position;int fingers=e.Pointer.PointerDeviceType==Microsoft.UI.Input.PointerDeviceType.Mouse?1:binding.Fingers;recording.Down(e.Pointer.PointerId,p.X,p.Y,Environment.TickCount64,fingers,store.Value.MultiTouch.MaxSpacing);canvas.CapturePointer(e.Pointer);Redraw();status.Text=Services.Localization.T("正在录制：{0} / {1} 指",recording.Active,fingers);e.Handled=true;};
        canvas.PointerMoved+=(_,e)=>{if(!recording.Contains(e.Pointer.PointerId))return;moves++;var p=e.GetCurrentPoint(canvas).Position;recording.Move(e.Pointer.PointerId,Math.Clamp(p.X,0,canvas.ActualWidth),Math.Clamp(p.Y,0,canvas.ActualHeight));Redraw();e.Handled=true;};
        var released=new HashSet<uint>();
        canvas.PointerReleased+=(_,e)=>{if(!recording.Contains(e.Pointer.PointerId))return;ups++;var p=e.GetCurrentPoint(canvas).Position;recording.Move(e.Pointer.PointerId,p.X,p.Y);recording.Up(e.Pointer.PointerId);released.Add(e.Pointer.PointerId);canvas.ReleasePointerCapture(e.Pointer);released.Remove(e.Pointer.PointerId);Redraw();if(recording.Active==0)status.Text=Services.Localization.T(recording.Complete?"点击保存形状后生效。":"请按所选手指数同时落下并完整绘制，轨迹至少 60 DIP。");e.Handled=true;};
        void Cancel(){cancels++;recording.Reset();Redraw();status.Text=TouchAssistant.Services.Localization.T("绘制中断，请重新绘制。");}
        canvas.PointerCanceled+=(_,_)=>Cancel();
        canvas.PointerCaptureLost+=(_,e)=>{if(recording.Contains(e.Pointer.PointerId))Cancel();};
        Children.Add(Ui.Button("保存形状",()=>{if(!recording.Complete||recording.Active>0){status.Text=TouchAssistant.Services.Localization.T("请按所选手指数完整绘制后再保存，轨迹至少 60 DIP。");return;}binding.Points=new(draft);binding.Paths=recording.Paths.Count==binding.Fingers?recording.Paths.Values.Select(p=>new List<GesturePoint>(p)).ToList():new();store.Save();status.Text=TouchAssistant.Services.Localization.T("形状已保存。");}));
        Children.Add(Ui.Button("清除形状",()=>{recording.Reset();canvas.ReleasePointerCaptures();Redraw();binding.Points.Clear();binding.Paths.Clear();store.Save();status.Text=TouchAssistant.Services.Localization.T("形状已清除，不会触发。");}));
    }
}
