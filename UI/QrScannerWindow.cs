using System;
using System.IO;
using System.Linq;
using Windows.Media.Capture.Frames;
using System.Runtime.InteropServices.WindowsRuntime;
using System.Threading.Tasks;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;
using TouchAssistant.Services;
using Windows.Graphics.Imaging;
using Windows.Media.Capture;

namespace TouchAssistant.UI;

internal sealed class QrScannerWindow : Window
{
    private readonly TextBox result = new() { Header = TouchAssistant.Services.Localization.T("识别内容"), IsReadOnly = true, AcceptsReturn = true, TextWrapping = TextWrapping.Wrap, MinHeight = 100 };
    private readonly TextBlock status = Ui.Text("摄像头默认关闭。可选择打开摄像头、识别屏幕或图片。内容仅在本机处理。", 13);
    private readonly Image preview = new() { Height = 200, Stretch = Microsoft.UI.Xaml.Media.Stretch.Uniform };
    private readonly Native.OverlayTimer timer;
    private MediaCapture? camera;
    private MediaFrameReader? reader;
    private SoftwareBitmapSource? previewSource;
    private bool previewBusy,decodeBusy;private long lastDecode;
    private static readonly Core.UiExitLifetime cameraLifetime=new();
    private IDisposable? windowActivity;
    internal static void BeginHostExit()=>cameraLifetime.Close();
    internal static async Task<bool> ConfirmHostExitAsync(){
        try{await cameraLifetime.Close().WaitAsync(TimeSpan.FromSeconds(3));return !cameraLifetime.Faulted;}
        catch{return false;}
    }
    private readonly System.Threading.SemaphoreSlim cameraGate=new(1,1);
    private Task frameTask=Task.CompletedTask,decodeTask=Task.CompletedTask;
    private bool processing, closed, cameraStarting;
    private int cameraEpoch;
    private readonly Button cameraButton;
    public QrScannerWindow()
    {
        Title=TouchAssistant.Services.Localization.T("TouchToys · 扫码"); Ui.SetAppIcon(this); SystemBackdrop = new Microsoft.UI.Xaml.Media.MicaBackdrop();
        var body = new StackPanel { Padding = new Thickness(24), Spacing = 14 };
        body.Children.Add(Ui.Text("扫码", 28)); body.Children.Add(status);
        body.Children.Add(Ui.Button("识别屏幕中的二维码", async () => await ReadScreen()));
        body.Children.Add(Ui.Button("选择二维码图片", async () => await ReadFile()));
        cameraButton = Ui.Button("打开摄像头", async () => await ToggleCamera()); body.Children.Add(cameraButton);
        body.Children.Add(preview); body.Children.Add(result);
        body.Children.Add(Ui.Button("复制内容", () => { if (closed||cameraLifetime.Closed||result.Text.Length == 0) return; var data = new Windows.ApplicationModel.DataTransfer.DataPackage(); data.SetText(result.Text); Windows.ApplicationModel.DataTransfer.Clipboard.SetContent(data); }));
        body.Children.Add(Ui.Button("打开识别的网址", () => { if(closed||cameraLifetime.Closed)return;if (Uri.TryCreate(result.Text, UriKind.Absolute, out var uri) && uri.Scheme is "http" or "https") SystemControl.Launch(uri.AbsoluteUri); else status.Text=TouchAssistant.Services.Localization.T("识别内容不是 HTTP / HTTPS 网址。"); }));
        Content = new ScrollViewer { Content = body };
        Native.Win32.GetCursorPos(out var p); double scale = Native.Win32.Scale(p); var area = Native.Win32.Monitor(p).rcWork;
        int w = Math.Min(area.Width, (int)(500 * scale)), h = Math.Min(area.Height, (int)(800 * scale)); AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(area.Left + (area.Width - w)/2, area.Top + (area.Height - h)/2, w,h));
        timer = new Native.OverlayTimer(DispatcherQueue); timer.Interval = TimeSpan.FromMilliseconds(50); timer.Tick += (_, _) => { if(!closed&&!cameraLifetime.Closed&&frameTask.IsCompleted)frameTask=ReadCamera(); };
        windowActivity=cameraLifetime.Enter()??throw new InvalidOperationException("Scanner host is exiting.");
        Closed += async (_, _) => {
            if(closed)return;
            closed=true;timer.Dispose();
            try{await StopCamera();}
            catch(Exception error){CleanupFailure(error,"Scanner.Close");}
            finally{windowActivity?.Dispose();windowActivity=null;}
        };
    }
    private void Display(string? text) { if (closed||cameraLifetime.Closed) return; result.Text = text ?? ""; status.Text = TouchAssistant.Services.Localization.T(text == null ? "没有找到二维码，请调整距离或选择清晰图片。" : "识别成功。可以复制内容，或手动打开网址。"); }
    private async Task ReadScreen()
    {
        using var activity=Ui.EnterHostWork();if(activity==null)return;
        if (!await PrepareMode()||closed||Ui.HostExitStarted||cameraLifetime.Closed) return; processing = true;
        try { AppWindow.Hide(); await Task.Delay(250); if(closed||Ui.HostExitStarted||cameraLifetime.Closed||!Native.InputDesktopState.CanInteract())return;var text = await Task.Run(()=>cameraLifetime.Closed||!Native.InputDesktopState.CanInteract()?null:QrDecoder.Screen()); if (!closed&&!cameraLifetime.Closed&&Native.InputDesktopState.CanInteract()) { Activate(); Display(text); } }
        catch (Exception e) { if (!closed&&!cameraLifetime.Closed&&Native.InputDesktopState.CanInteract()) { Activate(); status.Text = e.Message; } }
        finally { processing = false; }
    }
    private async Task ReadFile()
    {
        using var activity=Ui.EnterHostWork();if(activity==null)return;
        if (!await PrepareMode()||closed||Ui.HostExitStarted||cameraLifetime.Closed) return; processing = true;
        try
        {
            var path=await TouchFilePicker.Pick(this,"选择二维码图片",".png",".jpg",".jpeg",".bmp",".webp");if(path==null||closed||Ui.HostExitStarted||cameraLifetime.Closed)return;
            using var source=File.OpenRead(path);using var input=source.AsRandomAccessStream(); var decoder = await BitmapDecoder.CreateAsync(input);
            double scale = Math.Min(1, 4096d / Math.Max(decoder.PixelWidth, decoder.PixelHeight));
            var transform = new BitmapTransform { ScaledWidth = (uint)Math.Max(1, decoder.PixelWidth * scale), ScaledHeight = (uint)Math.Max(1, decoder.PixelHeight * scale) };
            using var bitmap = await decoder.GetSoftwareBitmapAsync(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Ignore, transform, ExifOrientationMode.RespectExifOrientation, ColorManagementMode.DoNotColorManage);
            int w = bitmap.PixelWidth, h = bitmap.PixelHeight;
            byte[] pixels = new byte[checked(w * h * 4)]; bitmap.CopyToBuffer(pixels.AsBuffer());
            if(closed||cameraLifetime.Closed||Ui.HostExitStarted)return;Display(await Task.Run(() => cameraLifetime.Closed?null:QrDecoder.Decode(pixels, w,h)));
        }
        catch (Exception e) { if (!closed&&!cameraLifetime.Closed) status.Text=TouchAssistant.Services.Localization.T("无法识别图片：") + e.Message; }
        finally { processing = false; }
    }
    private async Task ToggleCamera()
    {
        if(cameraStarting||closed||switchingMode||processing||cameraLifetime.Closed||!Native.InputDesktopState.CanInteract())return;
        cameraStarting=true;cameraButton.IsEnabled=false;
        await cameraGate.WaitAsync();
        MediaCapture? capture=null;MediaFrameReader? opened=null;bool startRequested=false;
        try{
            if(closed||cameraLifetime.Closed)return;
            if(camera!=null){await StopCameraCore();if(!closed)status.Text=TouchAssistant.Services.Localization.T("摄像头已关闭。");return;}
            status.Text=TouchAssistant.Services.Localization.T("正在打开摄像头…");int epoch=++cameraEpoch;
            capture=new MediaCapture();
            await capture.InitializeAsync(new MediaCaptureInitializationSettings{StreamingCaptureMode=StreamingCaptureMode.Video,SharingMode=MediaCaptureSharingMode.ExclusiveControl,MemoryPreference=MediaCaptureMemoryPreference.Cpu});
            if(closed||epoch!=cameraEpoch||cameraLifetime.Closed||!Native.InputDesktopState.CanInteract())return;
            var input=capture.FrameSources.Values.FirstOrDefault(x=>x.Info.SourceKind==MediaFrameSourceKind.Color&&x.Info.MediaStreamType is MediaStreamType.VideoPreview or MediaStreamType.VideoRecord)??throw new InvalidOperationException(TouchAssistant.Services.Localization.T("未找到彩色视频源。"));
            var format=input.SupportedFormats.Where(f=>f.VideoFormat.Width<=1280&&f.VideoFormat.Height<=720)
                .OrderBy(f=>Math.Abs((long)f.VideoFormat.Width-640)).ThenBy(f=>Math.Abs(f.FrameRate.Numerator/(double)Math.Max(1,f.FrameRate.Denominator)-30)).FirstOrDefault();
            if(format!=null)await input.SetFormatAsync(format);
            if(closed||epoch!=cameraEpoch||cameraLifetime.Closed||!Native.InputDesktopState.CanInteract())return;
            var video=input.CurrentFormat.VideoFormat;double ratio=Math.Min(640d/video.Width,480d/video.Height);
            opened=await capture.CreateFrameReaderAsync(input,Windows.Media.MediaProperties.MediaEncodingSubtypes.Bgra8,new BitmapSize{Width=(uint)Math.Max(1,video.Width*ratio),Height=(uint)Math.Max(1,video.Height*ratio)});
            if(closed||epoch!=cameraEpoch||cameraLifetime.Closed||!Native.InputDesktopState.CanInteract())return;
            opened.AcquisitionMode=MediaFrameReaderAcquisitionMode.Realtime;
            startRequested=true;
            if(await opened.StartAsync()!=MediaFrameReaderStartStatus.Success)throw new InvalidOperationException(TouchAssistant.Services.Localization.T("摄像头视频流启动失败。"));
            if(closed||epoch!=cameraEpoch||cameraLifetime.Closed||!Native.InputDesktopState.CanInteract())return;
            previewSource=new SoftwareBitmapSource();preview.Source=previewSource;
            reader=opened;camera=capture;opened=null;capture=null;lastDecode=0;
            cameraButton.Content=TouchAssistant.Services.Localization.T("关闭摄像头");status.Text=TouchAssistant.Services.Localization.T("摄像头识别中，请将二维码放入画面。");timer.Start();
        }catch(Exception error){Diagnostics.Error(error,"Scanner.Start");if(!closed)status.Text=TouchAssistant.Services.Localization.T("摄像头不可用：")+error.Message;}
        finally{try{await ReleaseCamera(opened,capture,startRequested);}finally{cameraGate.Release();cameraStarting=false;if(!closed&&!cameraLifetime.Closed)cameraButton.IsEnabled=true;}}
    }
    private bool switchingMode;
    private async Task<bool> PrepareMode()
    {
        if(switchingMode||closed||processing||cameraStarting||cameraLifetime.Closed)return false;
        switchingMode=true;
        try{await StopCamera();return !closed;}
        finally{switchingMode=false;}
    }
    private async Task StopCamera()
    {
        // Stop accepting frames immediately, including while initialization is in flight.
        cameraEpoch++;timer.Stop();
        await cameraGate.WaitAsync();
        try{await StopCameraCore();}
        catch(Exception error){CleanupFailure(error,"Scanner.Stop");}
        finally{cameraGate.Release();}
    }
    private async Task StopCameraCore()
    {
        cameraEpoch++;timer.Stop();
        var old=camera;var oldReader=reader;var source=previewSource;
        camera=null;reader=null;
        // Never dispose a reader/capture while a borrowed frame is still uploading.
        try{await Task.WhenAll(frameTask,decodeTask);}catch(Exception error){CleanupFailure(error,"Scanner.Drain");}
        try{preview.Source=null;}catch(Exception error){CleanupFailure(error,"Scanner.Detach");}previewSource=null;
        await ReleaseCamera(oldReader,old);
        try{source?.Dispose();}catch(Exception error){CleanupFailure(error,"Scanner.PreviewDispose");}
        if(!closed)cameraButton.Content=TouchAssistant.Services.Localization.T("打开摄像头");
    }
    private static void CleanupFailure(Exception error,string source){cameraLifetime.RecordFailure();Diagnostics.Error(error,source);}
    private static async Task ReleaseCamera(MediaFrameReader? oldReader,MediaCapture? old,bool stopRequested=true)
    {
        try{if(stopRequested&&oldReader!=null)await oldReader.StopAsync();}catch(Exception error){CleanupFailure(error,"Scanner.Stop");}
        try{oldReader?.Dispose();}catch(Exception error){CleanupFailure(error,"Scanner.ReaderDispose");}
        try{old?.Dispose();}catch(Exception error){CleanupFailure(error,"Scanner.CaptureDispose");}
    }
    private async Task ReadCamera()
    {
        if(previewBusy||reader==null||previewSource==null||closed||cameraLifetime.Closed)return;if(!Native.InputDesktopState.CanInteract()){_ = StopCamera();return;}previewBusy=true;int epoch=cameraEpoch;
        try{
            using var frame=reader.TryAcquireLatestFrame();using var raw=frame?.VideoMediaFrame?.SoftwareBitmap;if(raw==null)return;
            using var converted=raw.BitmapPixelFormat==BitmapPixelFormat.Bgra8&&raw.BitmapAlphaMode==BitmapAlphaMode.Premultiplied?null:SoftwareBitmap.Convert(raw,BitmapPixelFormat.Bgra8,BitmapAlphaMode.Premultiplied);var bitmap=converted??raw;
            await previewSource.SetBitmapAsync(bitmap);if(closed||epoch!=cameraEpoch||cameraLifetime.Closed||!Native.InputDesktopState.CanInteract())return;
            if(!decodeBusy&&Environment.TickCount64-lastDecode>=250){
                lastDecode=Environment.TickCount64;decodeBusy=true;int w=bitmap.PixelWidth,h=bitmap.PixelHeight;var pixels=System.Buffers.ArrayPool<byte>.Shared.Rent(checked(w*h*4));try{bitmap.CopyToBuffer(pixels.AsBuffer(0,w*h*4));decodeTask=DecodeCamera(pixels,w,h,epoch);}catch{System.Buffers.ArrayPool<byte>.Shared.Return(pixels,true);decodeBusy=false;throw;}
            }
        }catch(Exception e){if(!closed&&!cameraLifetime.Closed&&epoch==cameraEpoch){Diagnostics.Error(e,"Scanner.Frame");status.Text=TouchAssistant.Services.Localization.T("无法读取摄像头：")+e.Message;_ = StopCamera();}}
        finally{previewBusy=false;}
    }
    private async Task DecodeCamera(byte[] pixels,int w,int h,int epoch)
    {
        try{string? text=await Task.Run(()=>QrDecoder.Decode(pixels,w,h));if(!closed&&!cameraLifetime.Closed&&epoch==cameraEpoch&&text!=null){Display(text);_ = StopCamera();}}
        catch(Exception e){Diagnostics.Error(e,"Scanner.Decode");}finally{System.Buffers.ArrayPool<byte>.Shared.Return(pixels,true);decodeBusy=false;}
    }
    internal async Task CheckLifecycleAsync()
    {
        Activate();await Task.Delay(100);
        if(camera!=null||reader!=null||cameraStarting||timer.IsRunning)throw new InvalidOperationException("扫码页面默认启动了摄像头。");
        for(int i=0;i<20;i++){
            var frame=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);var decode=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
            frameTask=frame.Task;decodeTask=decode.Task;
            var first=StopCamera();var repeated=StopCamera();await Task.Delay(5);
            if(first.IsCompleted||repeated.IsCompleted||cameraGate.CurrentCount!=0)throw new InvalidOperationException("释放没有等待帧任务。");
            frame.SetResult();await Task.Delay(5);if(first.IsCompleted)throw new InvalidOperationException("释放没有等待解码任务。");
            decode.SetResult();await Task.WhenAll(first,repeated);
            if(cameraGate.CurrentCount!=1||previewSource!=null)throw new InvalidOperationException("重复关闭未正确释放状态。");
        }
    }
}
