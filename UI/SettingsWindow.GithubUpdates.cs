using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using TouchAssistant.Services;

namespace TouchAssistant.UI;

internal sealed partial class SettingsWindow
{
    private FrameworkElement GithubUpdateControls()
    {
        var panel=new StackPanel{Spacing=8};
        var buttons=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8};
        var progress=new ProgressBar{Minimum=0,Maximum=100,Visibility=Visibility.Collapsed};
        var status=Ui.Description("");
        CancellationTokenSource? pending=null;
        GithubUpdates.Asset? discovered=null;
        Button? action=null;
        var cancel=Ui.Button("取消",()=>pending?.Cancel());
        cancel.Visibility=Visibility.Collapsed;
        bool Alive()=>!closed&&!Ui.HostExitStarted;
        action=Ui.Button("检查更新",async()=>
        {
            if(pending!=null||!Alive())return;
            using var cts=new CancellationTokenSource();
            using var work=Ui.EnterHostWork(cts.Cancel);
            if(work==null)return;
            pending=cts;
            action!.IsEnabled=false;cancel.Visibility=Visibility.Visible;
            progress.Visibility=Visibility.Visible;
            progress.IsIndeterminate=true;
            try
            {
                using var github=new GithubUpdates();
                if(discovered==null)
                {
                    status.Text=Localization.T("正在检查更新…");
                    var current=GithubUpdates.StableVersion(AppVersion.Current);
                    var arch=GithubUpdates.ArchitectureName(RuntimeInformation.OSArchitecture);
                    if(current==null||arch==null){status.Text=Localization.T("当前版本或系统架构不支持自动更新。");return;}
                    var result=await github.CheckAsync(current,arch,cts.Token);
                    if(!Alive()||cts.IsCancellationRequested)return;
                    if(result==null){status.Text=Localization.T("已是最新版本");return;}
                    discovered=result.Installer;
                    status.Text=discovered==null?Localization.T("发现新版本 {0}，但没有适用于当前系统的可验证安装包。",result.Version):
                        Localization.T("发现新版本 {0}（{1:F1} MB）",discovered.Version,discovered.Size/1048576.0);
                }
                else
                {
                    status.Text=Localization.T("正在下载并验证更新…");
                    progress.IsIndeterminate=false;progress.Value=0;
                    var report=new Progress<int>(p=>{if(Alive()&&ReferenceEquals(pending,cts)){progress.Value=p;status.Text=Localization.T("正在下载并验证更新…")+" "+p+"%";}});
                    await github.InstallAsync(discovered,report,GithubUpdates.StartInstaller,cts.Token);
                    if(Alive())status.Text=Localization.T("已打开安装程序，请按安装界面提示完成更新。");
                    discovered=null;
                }
            }
            catch(OperationCanceledException){if(Alive())status.Text=Localization.T(cts.IsCancellationRequested?"已取消更新。":"无法完成更新，请稍后重试。");}
            catch(Exception error)
            {
                Diagnostics.Error(error,"Github.Update");
                if(Alive())status.Text=Localization.T(error is InvalidDataException?"更新校验失败，安装程序未启动。":"无法完成更新，请稍后重试。");
            }
            finally
            {
                pending=null;
                if(Alive())
                {
                    action.Content=Localization.T(discovered==null?"检查更新":"下载并安装更新");
                    action.IsEnabled=true;cancel.Visibility=Visibility.Collapsed;progress.Visibility=Visibility.Collapsed;
                }
            }
        });
        panel.Unloaded+=(_,_)=>pending?.Cancel();
        Closed+=(_,_)=>pending?.Cancel();
        buttons.Children.Add(action);buttons.Children.Add(cancel);
        panel.Children.Add(buttons);panel.Children.Add(progress);panel.Children.Add(status);
        return panel;
    }
}
