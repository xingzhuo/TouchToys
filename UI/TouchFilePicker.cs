using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Markup;
using TouchAssistant.Native;
namespace TouchAssistant.UI;
internal sealed class TouchFilePicker:Window
{
    private sealed record Entry(string Path,bool Folder){public string Label=>(Folder?"📁  ":"📄  ")+System.IO.Path.GetFileName(Path.TrimEnd('\\'));}
    private readonly TaskCompletionSource<string?> completion=new(TaskCreationOptions.RunContinuationsAsynchronously);
    private readonly ListView list=new(){SelectionMode=ListViewSelectionMode.Single,IsItemClickEnabled=true};
    private readonly TextBox address=new(){MinHeight=48,PlaceholderText = TouchAssistant.Services.Localization.T("文件夹或文件的完整路径")};
    private readonly TextBlock status=Ui.Text("",12);private readonly Button choose=new(){Content=TouchAssistant.Services.Localization.T("选择文件"),MinHeight=56,IsEnabled=false};private readonly string[] extensions;
    private string directory="";private string? pendingPath;private bool closed,busy;private readonly nint owner;
    [System.Runtime.InteropServices.DllImport("user32")]private static extern bool EnableWindow(nint h,bool enable);
    private static nint SetWindowLong(nint h,int index,nint value) => TouchAssistant.Native.WindowLong.Set(h, index, value);
    private TouchFilePicker(Window parent,string title,string[] extensions)
    {
        this.extensions=extensions;Title=TouchAssistant.Services.Localization.T(title);Ui.SetAppIcon(this);SystemBackdrop=new Microsoft.UI.Xaml.Media.MicaBackdrop();owner=Ui.Handle(parent);SetWindowLong(Ui.Handle(this),-8,owner);
        var root=new Grid{Padding=new Thickness(20),RowSpacing=12};for(int i=0;i<5;i++)root.RowDefinitions.Add(new(){Height=i==3?new GridLength(1,GridUnitType.Star):GridLength.Auto});
        var heading=Ui.Text(title,24);root.Children.Add(heading);
        var nav=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8};
        void Shortcut(string label,Func<string> path){var b=Ui.Button(label,async()=>await Navigate(path()));b.MinHeight=48;nav.Children.Add(b);}
        Shortcut("上一级",()=>directory.Length==0?Environment.GetFolderPath(Environment.SpecialFolder.UserProfile):Directory.GetParent(directory)?.FullName??directory);Shortcut("桌面",()=>Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory));Shortcut("文档",()=>Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments));Shortcut("下载",()=>Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),"Downloads"));
        var drives=Ui.Button("磁盘",()=>{if(busy)return;list.ItemsSource=DriveInfo.GetDrives().Select(d=>new Entry(d.Name,true)).ToList();choose.IsEnabled=false;});drives.MinHeight=48;nav.Children.Add(drives);Grid.SetRow(nav,1);root.Children.Add(nav);
        var location=new Grid{ColumnSpacing=8};location.ColumnDefinitions.Add(new());location.ColumnDefinitions.Add(new(){Width=GridLength.Auto});location.Children.Add(address);var go=Ui.Button("前往",async()=>await Navigate(address.Text));go.MinHeight=48;Grid.SetColumn(go,1);location.Children.Add(go);Grid.SetRow(location,2);root.Children.Add(location);address.KeyDown+=async(_,e)=>{if(e.Key==Windows.System.VirtualKey.Enter)await Navigate(address.Text);};
        list.ItemTemplate=(DataTemplate)XamlReader.Load("<DataTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation'><TextBlock Text='{Binding Label}' FontSize='18' MinHeight='56' Padding='12,16' TextTrimming='CharacterEllipsis'/></DataTemplate>");
        list.ItemClick+=async(_,e)=>{if(e.ClickedItem is Entry {Folder:true} entry)await Navigate(entry.Path);};list.SelectionChanged+=(_,_)=>choose.IsEnabled=list.SelectedItem is Entry {Folder:false};Grid.SetRow(list,3);root.Children.Add(list);
        var footer=new Grid{RowSpacing=8,ColumnSpacing=12};footer.RowDefinitions.Add(new(){Height=GridLength.Auto});footer.RowDefinitions.Add(new(){Height=GridLength.Auto});footer.ColumnDefinitions.Add(new());footer.ColumnDefinitions.Add(new());Grid.SetColumnSpan(status,2);footer.Children.Add(status);
        choose.Click+=(_,_)=>{if(list.SelectedItem is Entry {Folder:false} selected&&File.Exists(selected.Path)){pendingPath=selected.Path;Close();}};choose.MinHeight=56;choose.IsEnabled=false;Grid.SetRow(choose,1);footer.Children.Add(choose);var cancel=Ui.Button("取消",()=>Close());cancel.MinHeight=56;Grid.SetRow(cancel,1);Grid.SetColumn(cancel,1);footer.Children.Add(cancel);Grid.SetRow(footer,4);root.Children.Add(footer);Content=root;
        Win32.GetWindowRect(owner,out var rect);var p=new Win32.POINT(rect.Left,rect.Top);var area=Win32.Monitor(p).rcWork;double dpi=Win32.Scale(p);int width=Math.Min(area.Width,(int)(760*dpi)),height=Math.Min(area.Height,(int)(680*dpi));AppWindow.MoveAndResize(new(area.Left+(area.Width-width)/2,area.Top+(area.Height-height)/2,width,height));
        Closed+=(_,_)=>{closed=true;EnableWindow(owner,true);completion.TrySetResult(Ui.HostExitStarted?null:pendingPath);};
    }
    private async Task Navigate(string path)
    {
        if(closed||busy)return;
        using var activity=Ui.EnterHostWork();if(activity==null)return;
        try{
            path=Path.GetFullPath(Environment.ExpandEnvironmentVariables(path.Trim().Trim('"')));
            if(File.Exists(path)){if(!extensions.Contains(Path.GetExtension(path),StringComparer.OrdinalIgnoreCase)){status.Text=TouchAssistant.Services.Localization.T("请选择允许的文件类型：")+string.Join("、",extensions);return;}pendingPath=path;Close();return;}
            busy=true;list.IsEnabled=false;choose.IsEnabled=false;status.Text=TouchAssistant.Services.Localization.T("正在读取…");
            var entries=await Task.Run(()=>Directory.EnumerateFileSystemEntries(path).Where(p=>Directory.Exists(p)||extensions.Contains(Path.GetExtension(p),StringComparer.OrdinalIgnoreCase)).Take(2000).Select(p=>new Entry(p,Directory.Exists(p))).OrderByDescending(e=>e.Folder).ThenBy(e=>e.Label,StringComparer.CurrentCultureIgnoreCase).ToList());
            if(closed||Ui.HostExitStarted)return;directory=address.Text=path;list.ItemsSource=entries;status.Text=entries.Count>=2000?"仅显示前 2000 项，可输入完整路径定位文件。":"单击进入文件夹；选中文件后点击“选择文件”。";
        }catch(Exception error){if(!closed)status.Text=TouchAssistant.Services.Localization.T("无法打开：")+error.Message;}finally{busy=false;if(!closed)list.IsEnabled=true;}
    }
    internal static async Task CheckAsync(Window owner,string path,Func<Window,string,Task> capture)
    {
        var picker=new TouchFilePicker(owner,"选择二维码图片",new[]{".png"});EnableWindow(Ui.Handle(owner),false);
        try{
            Ui.Present(picker);picker.Activate();await picker.Navigate(System.IO.Path.GetDirectoryName(path)!);await Task.Delay(200);
            if(picker.list.Items.Count==0||picker.choose.MinHeight<48)throw new InvalidOperationException("触控文件列表为空或按钮过小。");
            await capture(picker,"touch-picker-v0818");
            picker.list.SelectedItem=picker.list.Items.Cast<Entry>().Single(e=>e.Path==path);
            if(!picker.choose.IsEnabled)throw new InvalidOperationException("选择文件后确认按钮未启用。");
            var peer=new Microsoft.UI.Xaml.Automation.Peers.ButtonAutomationPeer(picker.choose);((Microsoft.UI.Xaml.Automation.Provider.IInvokeProvider)peer.GetPattern(Microsoft.UI.Xaml.Automation.Peers.PatternInterface.Invoke)).Invoke();
            if(await picker.completion.Task!=path)throw new InvalidOperationException("选图返回路径错误。");
        }finally{if(!picker.closed)picker.Close();}
        var cancel=new TouchFilePicker(owner,"选择应用程序",new[]{".exe"});EnableWindow(Ui.Handle(owner),false);cancel.Close();if(await cancel.completion.Task!=null)throw new InvalidOperationException("取消结果错误。");
    }
    public static async Task<string?> Pick(Window owner,string title,params string[] extensions)
    {
        TouchFilePicker? picker=null;
        using var activity=Ui.EnterHostWork(()=>{if(picker!=null&&!picker.closed)picker.Close();});
        if(activity==null)return null;
        picker=new TouchFilePicker(owner,title,extensions);
        if(Ui.HostExitStarted){picker.Close();return null;}
        EnableWindow(Ui.Handle(owner),false);
        try{Ui.Present(picker);picker.Activate();_=picker.Navigate(Environment.GetFolderPath(extensions.Contains(".exe")?Environment.SpecialFolder.ProgramFiles:Environment.SpecialFolder.MyPictures));var selected=await picker.completion.Task;return Ui.HostExitStarted?null:selected;}finally{if(!picker.closed){try{picker.Close();}catch{Ui.RecordHostWorkFailure();throw;}if(!picker.closed)Ui.RecordHostWorkFailure();}}
    }
}
