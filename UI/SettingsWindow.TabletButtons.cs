using System;
using System.Linq;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using TouchAssistant.Models;
using TouchAssistant.Services;
namespace TouchAssistant.UI;
internal sealed partial class SettingsWindow
{
    private FrameworkElement BuildTabletButtons()
    {
        var outer=new StackPanel{Spacing=12};outer.Children.Add(Ui.Text("电源键和音量键",20));
        var panel=new StackPanel{Spacing=12};var service=backend.TabletButtons;
        outer.Children.Add(Ui.Description("此功能暂时只实际检验过Surface pro X，不保证其它设备的可用性。如不可用，可尝试适配流程。",12));outer.Children.Add(Ui.Card(panel));
        var connection=Ui.Text("",14);var connectionRow=new StackPanel{Orientation=Orientation.Horizontal,Spacing=12};connectionRow.Children.Add(connection);panel.Children.Add(connectionRow);
        var buttons=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8};
        Action adaptAction=()=>{},scanVolumesAction=()=>{},nativeInputChanged=()=>{},nativeVolumeChanged=()=>{},saveSelectionAction=()=>{},verifyAction=()=>{},cancelVerifyAction=()=>{},nativeModeChanged=()=>{};
        var adapt=Ui.Button("适配",()=>adaptAction());
        buttons.Children.Add(adapt);Action reconnectAction=()=>{};var reconnect=Ui.Button("重新连接",()=>reconnectAction());buttons.Children.Add(reconnect);
        var elevate=Ui.Button("以管理员权限重新连接",()=>backend.RestartElevated());buttons.Children.Add(elevate);panel.Children.Add(buttons);
        var progress=new ProgressBar{Minimum=0,Maximum=100,IsIndeterminate=true};progress.Width=100;progress.Height=4;connectionRow.Children.Add(progress);
        var status=Ui.Text("",13);status.TextWrapping=TextWrapping.Wrap;panel.Children.Add(status);
        var input=new ComboBox{Header=Localization.T("机身按键输入设备"),HorizontalAlignment=HorizontalAlignment.Stretch};
        panel.Children.Add(input);
        var verify=Ui.Button("验证按键",()=>verifyAction());panel.Children.Add(verify);
        var cancelVerify=Ui.Button("\u53d6\u6d88\u9a8c\u8bc1",()=>cancelVerifyAction());
        cancelVerify.Visibility=Visibility.Collapsed;panel.Children.Add(cancelVerify);
        var guide=Ui.Description("先将系统电源按键设为“不执行任何操作”。点击验证按键后，依次短按并松开电源键、音量+、音量-，不要长按。按键没有反应时，请在上方更换输入设备选项后重新验证。",12);panel.Children.Add(guide);
        var consumer=new ComboBox{Header=Localization.T("机身音量子设备"),HorizontalAlignment=HorizontalAlignment.Stretch};
        bool sync=false;object? lastVolumes=null;var volumeStatus=Ui.Text("",12);volumeStatus.TextWrapping=TextWrapping.Wrap;
        input.SelectionChanged+=(_,_)=>{if(Ui.HostExitStarted||sync||input.SelectedIndex<0)return;if(service==null){nativeInputChanged();return;}service.SelectInput(service.Inputs[input.SelectedIndex]);};
        consumer.SelectionChanged+=(_,_)=>{if(Ui.HostExitStarted||sync||consumer.SelectedIndex<0)return;if(service==null){nativeVolumeChanged();return;}store.Value.TabletButtons.VolumeDevice=service.Volumes[consumer.SelectedIndex].Id;store.Save();};
        string[] modes={"None","Block","Restore"};
        var mode=new ComboBox{Header=Localization.T("屏蔽音量键"),ItemsSource=new[]{"不屏蔽","屏蔽","不屏蔽，按下音量键后自动维持音量"}.Select(Localization.T).ToArray(),HorizontalAlignment=HorizontalAlignment.Stretch};panel.Children.Add(mode);
        mode.SelectionChanged+=async(_,_)=>{
            if(sync||mode.SelectedIndex<0||mode.SelectedIndex>=modes.Length)return;
            if(service!=null)await service.SetMode(modes[mode.SelectedIndex],userRequestedElevation:true);else nativeModeChanged();
        };
        var nativeModeNotice=Ui.Text("",12);nativeModeNotice.TextWrapping=TextWrapping.Wrap;
        nativeModeNotice.Visibility=service==null?Visibility.Visible:Visibility.Collapsed;panel.Children.Add(nativeModeNotice);
        var enableSavedSuppression=Ui.Button("以管理员权限启用已保存的音量键屏蔽",async()=>{
            if(service?.CanEnableSavedVolumeSuppression==true)
                await service.SetMode(store.Value.TabletButtons.VolumeMode,userRequestedElevation:true);
        });
        enableSavedSuppression.Visibility=Visibility.Collapsed;panel.Children.Add(enableSavedSuppression);
        panel.Children.Add(Ui.Description("如需选择屏蔽音量键默认增加音量的系统行为，请扫描并选择音量子设备。",12));
        var scanVolumes=Ui.Button("扫描音量子设备",()=>scanVolumesAction());panel.Children.Add(scanVolumes);
        panel.Children.Add(volumeStatus);panel.Children.Add(consumer);
        var saveSelection=Ui.Button(Localization.T("\u4fdd\u5b58\u8bbe\u5907\u9009\u62e9"),()=>saveSelectionAction());
        saveSelection.Visibility=Visibility.Collapsed;panel.Children.Add(saveSelection);
        panel.Children.Add(Ui.Description("扫描超时请重试，或选择“不屏蔽，按下音量键后自动维持音量”。",12));
        panel.Children.Add(Ui.Description("启用屏蔽后，按下机身音量键不再调节音量，不影响键盘音量调节按键",12));
        panel.Children.Add(Ui.Description("不屏蔽时，机身音量键仍会触发绑定。自动维持音量会在松开后恢复按下前的音量和静音状态。",12));
        foreach(var group in new[]{new[]{4,5,6,7,8,9,10,11,14},new[]{0,1,2,3}}){
            var contents=new StackPanel{Spacing=12};foreach(int i in group){var editor=ActionEditor(0,TabletButtonSettings.Labels[i],custom:store.Value.TabletButtons.Actions[i.ToString()],appearance:false);contents.Children.Add(editor);}
            panel.Children.Add(new Expander{Header=Localization.T(group[0]==4?"音量键":"电源键"),Content=contents,HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch});
        }
        TouchAssistant.Native.NativeSettingsClient.TabletRuntimeSnapshot? nativeState=null;
        bool nativeBusy=false,nativeLoaded=false;
        TouchAssistant.Native.NativeSettingsClient.TabletCandidate[]? candidates=null;
        System.Threading.CancellationTokenSource? scanLifetime=null;
        int previewReader=-1,previewVolume=-1;
        Guid scanToken=Guid.Empty;
        bool committing=false,verifying=false;
        string? scanMessage=null;
        void RetirePage(){if(!nativeLoaded&&!nativeBusy&&scanToken==Guid.Empty)tabletStops.Remove(StopSelection);}
        void StopSelection(){
            if(nativeOwnerLost){scanLifetime?.Cancel();scanToken=Guid.Empty;candidates=null;previewReader=previewVolume=-1;RetirePage();return;}
            if(committing)throw new InvalidOperationException("Tablet device selection is still saving.");
            scanLifetime?.Cancel();
            if(nativeBusy)throw new InvalidOperationException("Tablet operation is still completing. Cancellation has been requested; close again after release is confirmed.");
            if(scanToken!=Guid.Empty){
                backend.EndTabletSelectionAsync(scanToken).GetAwaiter().GetResult();
                scanToken=Guid.Empty;
            }
            candidates=null;previewReader=previewVolume=-1;RetirePage();
        }
        async System.Threading.Tasks.Task SaveSelection(){
            if(closed||nativeOwnerLost||Core.RegisteredOneShot.RetirementFault||nativeBusy||!nativeLoaded||scanToken==Guid.Empty||candidates==null||
                previewReader<0||previewReader>=candidates.Length)return;
            var token=scanToken;nativeBusy=committing=true;Refresh();
            bool saved=false;
            try{
                FlushPendingSave();
                await backend.CommitTabletSelectionAsync(token,previewReader,previewVolume);
                saved=true;
            }catch(Exception error){
                scanMessage=error.Message;TouchAssistant.Services.Diagnostics.Error(error,"NativeTablet.Selection");
            }finally{
                try{if(!nativeOwnerLost)await backend.EndTabletSelectionAsync(token);else Core.RegisteredOneShot.RecordFault();scanToken=Guid.Empty;}
                catch(Exception error){saved=false;scanMessage=error.Message;TouchAssistant.Services.Diagnostics.Error(error,"NativeTablet.SelectionRelease");}
                candidates=null;previewReader=previewVolume=-1;
                committing=nativeBusy=false;RetirePage();if(nativeLoaded&&!closed&&!nativeOwnerLost)Refresh();
            }
            if(saved&&!closed&&!nativeOwnerLost){
                backend.Report("\u8bbe\u5907\u9009\u62e9\u5df2\u4fdd\u5b58\uff0c\u672a\u542f\u7528\u8bbe\u5907\u62e6\u622a\u3002");
                backend.TabletSelectionSaved();
            }
        }

        async System.Threading.Tasks.Task ScanNative(){
            if(closed||nativeOwnerLost||Core.RegisteredOneShot.RetirementFault||nativeBusy||!nativeLoaded)return;
            try{StopSelection();}catch(Exception error){backend.Report(error.Message);return;}
            nativeBusy=true;scanMessage=null;Refresh();
            using var lifetime=new System.Threading.CancellationTokenSource();scanLifetime=lifetime;
            try{
                FlushPendingSave();
                var grant=await backend.ScanTabletSelectionAsync(store.NativeRevision,lifetime.Token);
                var result=grant.Readers;
                scanToken=grant.Token;
                if(!nativeLoaded||lifetime.IsCancellationRequested||result.Length==0||nativeOwnerLost){
                    if(!nativeOwnerLost)await backend.EndTabletSelectionAsync(grant.Token);else Core.RegisteredOneShot.RecordFault();
                    scanToken=Guid.Empty;
                }
                if(nativeLoaded&&!lifetime.IsCancellationRequested){
                    candidates=result;
                    previewReader=Array.FindIndex(result,r=>string.Equals(r.Path,store.Value.TabletButtons.InputPath,StringComparison.OrdinalIgnoreCase));
                    previewVolume=previewReader<0?-1:Array.FindIndex(result[previewReader].Volumes,v=>string.Equals(v,store.Value.TabletButtons.VolumeDevice,StringComparison.OrdinalIgnoreCase));
                    scanMessage=result.Length==0?"\u672a\u627e\u5230\u5408\u683c\u7684\u5e73\u677f\u6309\u952e HID \u8bbe\u5907\u3002":"\u5df2\u53d1\u73b0\u5019\u9009\u8bbe\u5907\uff0c\u4ec5\u4f9b\u9884\u89c8\uff0c\u5c1a\u672a\u4fdd\u5b58\u3002";
                }
            }catch(OperationCanceledException){scanMessage="\u626b\u63cf\u5df2\u53d6\u6d88\u6216\u8d85\u65f6\u3002";}
            catch(Exception error){if(nativeLoaded){scanMessage=error.Message;TouchAssistant.Services.Diagnostics.Error(error,"NativeTablet.Scan");}}
            finally{scanLifetime=null;nativeBusy=false;RetirePage();if(nativeLoaded&&!closed&&!nativeOwnerLost)Refresh();}
        }
        string VerificationText(TouchAssistant.Native.NativeSettingsClient.TabletVerificationSnapshot p){
            if(p.Cleanup==2)return "\u9a8c\u8bc1\u8d44\u6e90\u91ca\u653e\u672a\u786e\u8ba4\uff0c\u8bf7\u4e0d\u8981\u7ee7\u7eed\u542f\u7528\u6309\u952e\u62e6\u622a\u3002";
            if(p.Passed)return "\u9a8c\u8bc1\u901a\u8fc7\uff1a15/15 \u79cd\u624b\u52bf\u5df2\u8bc6\u522b\uff0c\u8d44\u6e90\u5df2\u91ca\u653e\u3002";
            if(p.State>=2)return p.Cleanup==0?"\u6b63\u5728\u91ca\u653e\u9a8c\u8bc1\u8d44\u6e90\u2026":$"\u9a8c\u8bc1\u7ed3\u675f\uff1a{p.Step}/15\uff0c\u539f\u56e0\u4ee3\u7801 {p.Failure}\u3002";
            if(p.State==0)return $"\u9884\u70ed\uff1a\u4f9d\u6b21\u77ed\u6309\u7535\u6e90\u952e\u3001\u97f3\u91cf+\u3001\u97f3\u91cf-\uff0c\u7136\u540e\u5168\u90e8\u677e\u5f00\u3002 ({p.Warmup})";
            string[] instructions={
                "\u5355\u51fb\u7535\u6e90\u952e","\u5355\u51fb\u97f3\u91cf+","\u5355\u51fb\u97f3\u91cf-",
                "\u53cc\u51fb\u7535\u6e90\u952e","\u53cc\u51fb\u97f3\u91cf+","\u53cc\u51fb\u97f3\u91cf-",
                "\u4e09\u51fb\u7535\u6e90\u952e","\u4e09\u51fb\u97f3\u91cf+","\u4e09\u51fb\u97f3\u91cf-",
                "\u957f\u6309\u7535\u6e90\u952e 0.5-1 \u79d2\u540e\u677e\u5f00","\u957f\u6309\u97f3\u91cf+ 0.5-1 \u79d2","\u957f\u6309\u97f3\u91cf- 0.5-1 \u79d2",
                "\u6309\u4f4f\u7535\u6e90\u952e\uff0c\u77ed\u6309\u97f3\u91cf+","\u6309\u4f4f\u7535\u6e90\u952e\uff0c\u77ed\u6309\u97f3\u91cf-","\u540c\u65f6\u6309\u4f4f\u4e24\u4e2a\u97f3\u91cf\u952e"};
            return $"{p.Step}/15: {instructions[p.Step]} \u2014 \u677e\u5f00\u6240\u6709\u6309\u952e\u540e\u7b49\u5f85\u4e0b\u4e00\u9879\u3002";
        }
        async System.Threading.Tasks.Task VerifyNative(){
            if(closed||nativeOwnerLost||Core.RegisteredOneShot.RetirementFault||nativeBusy||!nativeLoaded||string.IsNullOrEmpty(store.Value.TabletButtons.InputPath))return;
            var dialog=new ContentDialog{
                XamlRoot=panel.XamlRoot,Title="\u5e73\u677f\u5b9e\u4f53\u6309\u952e\u9a8c\u8bc1",
                Content="\u8bf7\u5148\u4fdd\u5b58\u5176\u4ed6\u5de5\u4f5c\u3002\u9a8c\u8bc1\u53ea\u8bfb\u53d6\u5b9e\u4f53\u6309\u952e\uff0c\u4e0d\u8fd0\u884c\u7ed1\u5b9a\u52a8\u4f5c\uff0c\u4e0d\u963b\u6b62 Windows \u9ed8\u8ba4\u7684\u97f3\u91cf\u548c\u7535\u6e90\u884c\u4e3a\u3002\u4e0d\u8981\u957f\u6309\u7535\u6e90\u952e\u81f3\u5f3a\u5236\u5173\u673a\u3002",
                PrimaryButtonText="\u5f00\u59cb\u9a8c\u8bc1",CloseButtonText="\u53d6\u6d88",DefaultButton=ContentDialogButton.Close};
            if(await Ui.ShowContentDialogAsync(dialog)!=ContentDialogResult.Primary||Ui.HostExitStarted||!nativeLoaded||nativeBusy)return;
            try{StopSelection();FlushPendingSave();}catch(Exception error){backend.Report(error.Message);return;}
            using var lifetime=new System.Threading.CancellationTokenSource();scanLifetime=lifetime;
            nativeBusy=verifying=true;scanMessage="\u7b49\u5f85\u5b9e\u4f53\u6309\u952e\u2026";Refresh();
            try{
                var progressReport=new Progress<TouchAssistant.Native.NativeSettingsClient.TabletVerificationSnapshot>(value=>{
                    if(!nativeLoaded||!verifying||!ReferenceEquals(scanLifetime,lifetime)||lifetime.IsCancellationRequested)return;
                    scanMessage=VerificationText(value);Refresh();progress.IsIndeterminate=false;progress.Value=value.Step*100.0/15;
                });
                var result=await backend.VerifyTabletAsync(store.NativeRevision,progressReport,lifetime.Token);
                scanMessage=VerificationText(result);
            }catch(OperationCanceledException){scanMessage="\u5df2\u8bf7\u6c42\u53d6\u6d88\u9a8c\u8bc1\uff0c\u8bf7\u5237\u65b0\u72b6\u6001\u786e\u8ba4\u8bbe\u5907\u4efb\u52a1\u505c\u6b62\u3002";}
            catch(Exception error){scanMessage=error.Message;TouchAssistant.Services.Diagnostics.Error(error,"NativeTablet.Verify");}
            finally{scanLifetime=null;nativeBusy=verifying=false;RetirePage();if(nativeLoaded&&!closed&&!nativeOwnerLost)Refresh();}
        }
        async System.Threading.Tasks.Task SaveMode(int selected){
            if(closed||nativeOwnerLost||Core.RegisteredOneShot.RetirementFault||!nativeLoaded||nativeBusy||scanToken!=Guid.Empty||selected<0||selected>=modes.Length)return;
            if(modes[selected]==store.Value.TabletButtons.VolumeMode)return;
            nativeBusy=committing=true;Refresh();
            bool saved=false;
            try{
                FlushPendingSave();
                await backend.SetTabletVolumeModeAsync(store.NativeRevision,(byte)selected);
                saved=true;
            }catch(Exception error){
                scanMessage=error.Message;TouchAssistant.Services.Diagnostics.Error(error,"NativeTablet.VolumePreference");
            }finally{committing=nativeBusy=false;RetirePage();if(nativeLoaded&&!closed&&!nativeOwnerLost)Refresh();}
            if(saved&&!closed&&!nativeOwnerLost){
                backend.Report("\u97f3\u91cf\u6a21\u5f0f\u5df2\u4fdd\u5b58\u3002\u5c1a\u672a\u542f\u52a8\u97f3\u91cf\u4fdd\u62a4\u6216\u8bbe\u5907\u62e6\u622a\u3002");
                backend.TabletSelectionSaved();
            }
        }
        async System.Threading.Tasks.Task RefreshNative(){
            if(nativeBusy||!nativeLoaded)return;
            nativeBusy=true;Refresh();
            try{nativeState=await backend.QueryTabletRuntimeAsync();}
            finally{
                nativeBusy=false;
                // A read-only refresh can overlap Unloaded while an earlier preview is retained.
                // Retire the preview now; keep the page registered if release is uncertain.
                if(!nativeLoaded&&scanToken!=Guid.Empty)try{StopSelection();}catch(Exception error){TouchAssistant.Services.Diagnostics.Error(error,"NativeTablet.RefreshRelease");}
                RetirePage();if(nativeLoaded&&!closed&&!nativeOwnerLost)Refresh();
            }
        }
        void Refresh(){if(service==null){
            sync=true;try{
                usingReader(nativeState);
                elevate.IsEnabled=verify.IsEnabled=input.IsEnabled=consumer.IsEnabled=mode.IsEnabled=false;
                adapt.IsEnabled=scanVolumes.IsEnabled=!nativeBusy&&nativeState!=null&&!nativeState.Busy&&!nativeState.ReloadBlocked&&!nativeState.RelayRunning;
                verify.IsEnabled=adapt.IsEnabled&&!string.IsNullOrEmpty(store.Value.TabletButtons.InputPath);
                cancelVerify.Visibility=verifying?Visibility.Visible:Visibility.Collapsed;
                reconnect.Content=Localization.T("\u5237\u65b0\u72b6\u6001");reconnect.IsEnabled=!nativeBusy;
                progress.IsIndeterminate=true;progress.Visibility=nativeBusy?Visibility.Visible:Visibility.Collapsed;
                var saved=store.Value.TabletButtons;
                input.ItemsSource=string.IsNullOrEmpty(saved.InputPath)?Array.Empty<string>():new[]{saved.InputPath};
                input.SelectedIndex=string.IsNullOrEmpty(saved.InputPath)?-1:0;
                input.Visibility=string.IsNullOrEmpty(saved.InputPath)?Visibility.Collapsed:Visibility.Visible;
                consumer.ItemsSource=string.IsNullOrEmpty(saved.VolumeDevice)?Array.Empty<string>():new[]{saved.VolumeDevice};
                consumer.SelectedIndex=string.IsNullOrEmpty(saved.VolumeDevice)?-1:0;
                consumer.Visibility=string.IsNullOrEmpty(saved.VolumeDevice)?Visibility.Collapsed:Visibility.Visible;
                if(candidates!=null&&candidates.Length!=0){
                    input.ItemsSource=candidates.Select(r=>r.Name+" \u2014 "+r.Path).ToArray();
                    input.SelectedIndex=previewReader;input.Visibility=Visibility.Visible;input.IsEnabled=!nativeBusy;
                    var volumes=previewReader>=0&&previewReader<candidates.Length?candidates[previewReader].Volumes:Array.Empty<string>();
                    consumer.ItemsSource=new[]{Localization.T("\u4e0d\u9009\u62e9\u97f3\u91cf\u8bbe\u5907")}.Concat(volumes).ToArray();
                    consumer.SelectedIndex=previewVolume+1;consumer.Visibility=previewReader>=0?Visibility.Visible:Visibility.Collapsed;
                    consumer.IsEnabled=!nativeBusy&&previewReader>=0;
                }
                saveSelection.Visibility=scanToken!=Guid.Empty&&previewReader>=0?Visibility.Visible:Visibility.Collapsed;
                saveSelection.IsEnabled=!nativeBusy&&previewReader>=0&&
                    (!(saved.VolumeMode is "Block" or "Power")||previewVolume>=0);
                mode.IsEnabled=adapt.IsEnabled&&scanToken==Guid.Empty&&
                    nativeState!=null&&(nativeState.Lease==TouchAssistant.Native.NativeSettingsClient.TabletLeaseRuntime.Idle||
                    nativeState.Lease==TouchAssistant.Native.NativeSettingsClient.TabletLeaseRuntime.Restored);
                mode.SelectedIndex=Array.IndexOf(modes,saved.VolumeMode);
                nativeModeNotice.Text="\u5df2\u4fdd\u5b58\u6a21\u5f0f\uff1a"+saved.VolumeMode+
                    "\u3002\u5f53\u524d\u539f\u751f\u9a8c\u6536\u6a21\u5f0f\u4ec5\u4fdd\u5b58\u8bbe\u7f6e\uff1b\u5b9e\u9645\u4fdd\u62a4\u9700\u8981\u72ec\u7acb\u7684\u8f93\u5165\u6388\u6743\u3002";
                volumeStatus.Text=Localization.T(scanMessage??"\u5df2\u4fdd\u5b58\u7684\u8bbe\u5907\u9009\u62e9\u4e0d\u7b49\u4e8e\u5df2\u8fde\u63a5\u6216\u5df2\u9a8c\u8bc1\u3002");
            }finally{sync=false;}
            return;
        }sync=true;try{
            connection.Text=Localization.T("机身按键连接状态")+"："+Localization.T(service.Connected?"已连接":"未连接");elevate.Visibility=service.NeedsElevation?Visibility.Visible:Visibility.Collapsed;verify.Visibility=guide.Visibility=service.ScanCompleted&&service.InputSelected?Visibility.Visible:Visibility.Collapsed;reconnect.IsEnabled=elevate.IsEnabled=!service.Busy;input.IsEnabled=!service.Busy||service.Verifying;verify.IsEnabled=!service.Busy&&service.Connected;adapt.IsEnabled=mode.IsEnabled=!service.Busy;scanVolumes.IsEnabled=!service.Busy&&!service.Verifying;scanVolumes.Content=Localization.T(service.VolumeScanStatus.Contains("超时")?"重试扫描":"扫描音量子设备");consumer.IsEnabled=!service.Busy&&store.Value.TabletButtons.VolumeMode is "None" or "Restore";
            input.ItemsSource=service.Inputs;input.SelectedIndex=service.InputSelected?Array.IndexOf(service.Inputs,store.Value.TabletButtons.InputPath):-1;input.Visibility=service.ScanCompleted&&service.Inputs.Length>0?Visibility.Visible:Visibility.Collapsed;
            if(!ReferenceEquals(lastVolumes,service.Volumes)){lastVolumes=service.Volumes;consumer.ItemsSource=service.Volumes.Select(v=>v.Name+" · "+v.Id).ToArray();}volumeStatus.Text=service.VolumeScanStatus;consumer.SelectedIndex=Array.FindIndex(service.Volumes,v=>v.Id==store.Value.TabletButtons.VolumeDevice);consumer.Visibility=service.ScanCompleted||service.Volumes.Length>0?Visibility.Visible:Visibility.Collapsed;consumer.IsEnabled=consumer.IsEnabled&&service.Volumes.Length>0;
            progress.IsIndeterminate=service.Busy&&!service.Verifying;progress.Value=service.Progress;progress.Visibility=service.Busy&&!service.Verifying?Visibility.Visible:Visibility.Collapsed;
            nativeModeNotice.Visibility=enableSavedSuppression.Visibility=service.SavedVolumeSuppressionPending?Visibility.Visible:Visibility.Collapsed;
            nativeModeNotice.Text=Localization.T("已保存音量键屏蔽设置。为避免自动唤醒时弹出权限确认，本次未自动启用。");
            enableSavedSuppression.IsEnabled=service.CanEnableSavedVolumeSuppression;
            status.Visibility=service.Status==Localization.T("机身按键已连接")&&!service.Busy&&string.IsNullOrEmpty(service.SuppressionStatus)?Visibility.Collapsed:Visibility.Visible;
            status.Text=(service.Verifying?service.VerificationPrompt:service.Status)+(service.ManualRetryRequired&&service.Status!=Localization.T(TouchAssistant.Native.TabletButtonService.ManualRetryNotice)?" · "+Localization.T(TouchAssistant.Native.TabletButtonService.ManualRetryNotice):"")+(service.Verifying?" · "+Localization.T("已识别机身按键：{0}/3",service.SeenButtons):"")+(string.IsNullOrEmpty(service.SuppressionStatus)?"":" · "+Localization.T(service.SuppressionStatus switch{"Ready"=>"已连接","Blocked"=>"屏蔽","Restored"=>"不屏蔽","RestoreFailed"=>"音量子设备恢复失败，请在设备管理器中重新启用该设备。","Starting"=>"正在连接机身按键",_=>"未启用音量屏蔽，请检查设备或权限"}));if(!service.Busy)mode.SelectedIndex=Array.IndexOf(modes,store.Value.TabletButtons.VolumeMode);
        }finally{sync=false;}}
        void usingReader(TouchAssistant.Native.NativeSettingsClient.TabletRuntimeSnapshot? value){
            if(value==null){
                connection.Text=Localization.T(nativeBusy?"\u6b63\u5728\u67e5\u8be2\u539f\u751f\u72b6\u6001":"\u539f\u751f\u5e73\u677f\u6309\u952e\u72b6\u6001\u4e0d\u53ef\u7528");
                status.Text=Localization.T("\u672a\u786e\u8ba4\u5b9e\u9645\u786c\u4ef6\u72b6\u6001\u3002");
                return;
            }
            connection.Text=Localization.T(value.Reader switch{
                TouchAssistant.Native.NativeSettingsClient.TabletReaderRuntime.NotRequested=>"\u8bbe\u5907\u8bfb\u53d6\u5668\u672a\u542f\u7528",
                TouchAssistant.Native.NativeSettingsClient.TabletReaderRuntime.NotStarted=>"\u8bbe\u5907\u8bfb\u53d6\u5668\u672a\u542f\u52a8",
                TouchAssistant.Native.NativeSettingsClient.TabletReaderRuntime.Connected=>"\u8bbe\u5907\u8bfb\u53d6\u5668\u5df2\u8fde\u63a5",
                TouchAssistant.Native.NativeSettingsClient.TabletReaderRuntime.Disconnected=>"\u8bbe\u5907\u8bfb\u53d6\u5668\u5df2\u65ad\u5f00",
                _=>"\u8bbe\u5907\u8bfb\u53d6\u5668\u9519\u8bef"
            });
            var protection=Localization.T(value.Lease switch{
                TouchAssistant.Native.NativeSettingsClient.TabletLeaseRuntime.Idle=>"\u97f3\u91cf\u62e6\u622a\u672a\u542f\u52a8",
                TouchAssistant.Native.NativeSettingsClient.TabletLeaseRuntime.Starting=>"\u6b63\u5728\u542f\u52a8\u97f3\u91cf\u4fdd\u62a4",
                TouchAssistant.Native.NativeSettingsClient.TabletLeaseRuntime.Ready=>"\u97f3\u91cf\u4fdd\u62a4\u5c31\u7eea",
                TouchAssistant.Native.NativeSettingsClient.TabletLeaseRuntime.Blocked=>"\u97f3\u91cf\u8bbe\u5907\u5df2\u62e6\u622a",
                TouchAssistant.Native.NativeSettingsClient.TabletLeaseRuntime.Stopping=>"\u6b63\u5728\u6062\u590d\u97f3\u91cf\u8bbe\u5907",
                TouchAssistant.Native.NativeSettingsClient.TabletLeaseRuntime.Restored=>"\u97f3\u91cf\u8bbe\u5907\u5df2\u6062\u590d",
                TouchAssistant.Native.NativeSettingsClient.TabletLeaseRuntime.Failed=>"\u97f3\u91cf\u4fdd\u62a4\u5931\u8d25",
                _=>"\u97f3\u91cf\u8bbe\u5907\u6062\u590d\u672a\u786e\u8ba4"
            });
            status.Text=protection+(value.Error!=0?$" (Win32 {value.Error})":"")+
                (value.Busy?" | "+Localization.T("\u8bbe\u5907\u4efb\u52a1\u8fd0\u884c\u4e2d"):"")+
                (value.AudioFailed?" | "+Localization.T("\u97f3\u9891\u6062\u590d\u4e0d\u53ef\u7528"):"")+
                (value.ReloadBlocked?" | "+Localization.T("\u5b89\u5168\u6062\u590d\u963b\u585e"):"");
        }
        adaptAction=async()=>{if(service!=null)await service.Adapt();else await ScanNative();};
        scanVolumesAction=async()=>{if(service!=null)await service.ScanVolumes();else await ScanNative();};
        nativeInputChanged=()=>{previewReader=input.SelectedIndex;previewVolume=-1;Refresh();};
        nativeVolumeChanged=()=>{previewVolume=consumer.SelectedIndex-1;Refresh();};
        saveSelectionAction=async()=>await SaveSelection();
        verifyAction=async()=>{if(service!=null)await service.Verify();else await VerifyNative();};
        cancelVerifyAction=()=>scanLifetime?.Cancel();
        nativeModeChanged=async()=>await SaveMode(mode.SelectedIndex);
        reconnectAction=async()=>{if(service!=null)service.Reconnect();else await RefreshNative();};
        panel.Loaded+=async(_,_)=>{if(service!=null){service.Changed+=Refresh;Refresh();}else{nativeLoaded=true;tabletStops.Add(StopSelection);await RefreshNative();}};
        panel.Unloaded+=(_,_)=>{
            nativeLoaded=false;
            if(service!=null){service.Changed-=Refresh;return;}
            scanLifetime?.Cancel();
            if(!committing&&!nativeBusy)try{StopSelection();}catch(Exception error){TouchAssistant.Services.Diagnostics.Error(error,"NativeTablet.Unload");}
            RetirePage();
        };Refresh();return outer;
    }
}
