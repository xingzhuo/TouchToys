using System;
using System.Threading.Tasks;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using TouchAssistant.Models;
using TouchAssistant.Native;
using TouchAssistant.Services;
namespace TouchAssistant.UI;

internal sealed class SystemInputPage : StackPanel,IDisposable
{
    private readonly SystemInputControl control;
    private readonly SettingsStore store;
    private readonly TextBlock status=Ui.Text("",12);
    private readonly Slider opacity=new(){Width=480,MaxWidth=480,Minimum=40,Maximum=100,StepFrequency=1,Height=40,MinHeight=40};
    private readonly NumberBox percent=new(){Minimum=40,Maximum=100,SmallChange=1,LargeChange=5,Width=148,Height=40,MinHeight=40,VerticalAlignment=VerticalAlignment.Center,SpinButtonPlacementMode=NumberBoxSpinButtonPlacementMode.Inline};
    private readonly ComboBox candidates=new(){Header = TouchAssistant.Services.Localization.T("输入窗口（自动识别不准确时选择）"),HorizontalAlignment=HorizontalAlignment.Stretch};
    private readonly OverlayTimer apply;
    private bool syncing,closed,touchpad;
    private int Saved=>touchpad?store.Value.TouchpadOpacity:store.Value.TouchKeyboardOpacity;
    public SystemInputPage(SystemInputControl service,SettingsStore value)
    {
        control=service;store=value;touchpad=control.Layout=="系统触摸板";Spacing=14;Padding=new Thickness(28,0,28,28);
        Children.Add(Ui.Text(touchpad?"触摸板透明度独立保存；识别后自动应用。若系统宿主不支持，将保留原样。":"实验性功能：原生触摸键盘透明度。不同 Windows 版本和键盘布局可能不支持；设置自动保存，异常时可恢复 100%。",12));
        var opens=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8};
        opens.Children.Add(Ui.Button(touchpad?"切换触摸板":"切换触摸键盘",()=>Run(()=>{if(touchpad)App.CurrentApp.ToggleTouchpad();else App.CurrentApp.ToggleTouchKeyboard();})));Children.Add(opens);
        var auto=new ToggleSwitch{OnContent=TouchAssistant.Services.Localization.T("开"),OffContent=TouchAssistant.Services.Localization.T("关"),Header = TouchAssistant.Services.Localization.T("自动应用已保存的透明度"),IsOn=touchpad?store.Value.AutoTouchpadOpacity:store.Value.AutoNativeInputOpacity,BorderThickness=new Thickness(0),Background=new SolidColorBrush(Microsoft.UI.Colors.Transparent)};
        auto.Toggled+=(_,_)=>Run(()=>{if(touchpad)store.Value.AutoTouchpadOpacity=auto.IsOn;else store.Value.AutoNativeInputOpacity=auto.IsOn;store.Save();if(auto.IsOn)control.ScheduleAutoApply();else control.Restore();});Children.Add(Ui.Card(auto));
        opacity.Value=percent.Value=Math.Clamp(Saved,40,100);opacity.VerticalAlignment=VerticalAlignment.Center;percent.Loaded+=(_,_)=>SettingsWindow.StyleNumber(percent);opacity.Loaded+=(_,_)=>SettingsWindow.StyleSlider(opacity);
        Children.Add(Ui.Text("不透明度（100% 为完全不透明）",16));var row=new Grid{ColumnSpacing=8,MaxWidth=1100,HorizontalAlignment=HorizontalAlignment.Left};row.ColumnDefinitions.Add(new());row.ColumnDefinitions.Add(new(){Width=GridLength.Auto});row.Children.Add(opacity);Grid.SetColumn(percent,1);row.Children.Add(percent);row.ColumnDefinitions.Add(new(){Width=GridLength.Auto});var restore=Ui.Button("恢复 100%",()=>SetValue(100));Grid.SetColumn(restore,2);row.Children.Add(restore);Children.Add(row);        status.IsTextSelectionEnabled=true;Children.Add(status);
        apply=new OverlayTimer(DispatcherQueue);apply.Interval=TimeSpan.FromMilliseconds(100);apply.IsRepeating=false;apply.Tick+=(_,_)=>Run(()=>{store.Save();control.ApplyOpacity(Saved);});
        opacity.ValueChanged+=(_,_)=>{if(!syncing)SetValue(opacity.Value);};percent.ValueChanged+=(_,_)=>{if(!syncing&&double.IsFinite(percent.Value))SetValue(percent.Value);};
        var advanced=new StackPanel{Spacing=10};advanced.Children.Add(candidates);
        advanced.Children.Add(Ui.Button("重新识别输入面板",async()=>await Refresh()));
        advanced.Children.Add(Ui.Text("通常无需选择窗口；多个候选时选一次即可记住。切换键盘布局后可重新识别。",12));
        advanced.Children.Add(Ui.Button("恢复原始透明度",()=>Run(()=>{apply.Stop();control.ResetControl();candidates.ItemsSource=null;})));
        advanced.Children.Add(Ui.Button(touchpad?"系统任务栏设置":"系统键盘设置",()=>Run(()=>SystemControl.Launch(touchpad?"ms-settings:taskbar":"ms-settings:typing"))));
        advanced.Children.Add(Ui.Button("保存诊断报告",()=>Run(()=>status.Text=TouchAssistant.Services.Localization.T("已保存：")+control.WriteReport())));
        Children.Add(new Expander{Header = TouchAssistant.Services.Localization.T("识别与恢复"),Content=advanced,HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch});
        candidates.SelectionChanged+=async(_,_)=>{if(closed||syncing||candidates.SelectedItem is not SystemInputControl.Candidate c)return;try{await control.SelectAsync(c);if(closed)return;if(touchpad){store.Value.TouchpadOpacityTarget=SystemInputControl.Signature(c);NativeTouchpad.Remember(c);}else store.Value.NativeInputOpacityTarget=SystemInputControl.Signature(c);store.Save();control.ApplyOpacity(Saved);}catch(Exception error){ShowError(error);}};
        control.Changed+=Update;Loaded+=async(_,_)=>{if(!Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--smoke-test"))await Refresh();};Update();
    }
    private void SetValue(double value){if(closed)return;int next=(int)Math.Clamp(Math.Round(value),40,100);syncing=true;opacity.Value=percent.Value=next;syncing=false;if(touchpad)store.Value.TouchpadOpacity=next;else store.Value.TouchKeyboardOpacity=next;apply.Stop();apply.Start();}
    private async Task Refresh(){if(closed)return;try{var list=await control.RefreshOpacityTarget();if(closed)return;syncing=true;candidates.ItemsSource=list;candidates.SelectedItem=control.Target;syncing=false;Update();}catch(Exception error){syncing=false;ShowError(error);}}
    private void Run(Action action){if(closed)return;try{action();}catch(Exception error){ShowError(error);}}
    private void ShowError(Exception error){Diagnostics.Error(error,"NativeInput.Opacity");if(!closed)status.Text=TouchAssistant.Services.Localization.T("暂未应用：")+error.Message;}
    private void Update(){if(!closed)status.Text=Localization.T(control.Status);}
    internal void CheckPercentSteps()
    {
        int original=Saved;SetValue(73);if(opacity.Value!=73||percent.Value!=73||Saved!=73)throw new InvalidOperationException("不支持 1% 调整。");SetValue(74);if(Saved!=74)throw new InvalidOperationException("步进错误。");SetValue(original);apply.Stop();
    }
    public void Dispose(){if(closed)return;closed=true;bool pending=apply.IsRunning;apply.Dispose();control.Changed-=Update;if(pending){try{store.Save();}catch(Exception e){Diagnostics.Error(e,"Settings.CloseSave");}}}
}
