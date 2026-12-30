using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Windows.Forms;
using System.Drawing;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32;
using Windows.Management.Deployment;
[assembly:AssemblyVersion("0.8.55.3")]
static partial class DesktopSetup {
    const string Title="TouchToys 安装程序";
    static readonly Version Target=typeof(DesktopSetup).Assembly.GetName().Version;
    [DllImport("kernel32.dll",SetLastError=true)] static extern bool IsWow64Process2(IntPtr p,out ushort process,out ushort native);
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)]
    struct NativeVersionInfo { internal int Size,Major,Minor,Build,Platform; [MarshalAs(UnmanagedType.ByValTStr,SizeConst=128)] internal string ServicePack; }
    [DllImport("ntdll.dll",CharSet=CharSet.Unicode)] static extern int RtlGetVersion(ref NativeVersionInfo info);
    static int OsBuild(){var info=new NativeVersionInfo{Size=Marshal.SizeOf(typeof(NativeVersionInfo))};if(RtlGetVersion(ref info)!=0||info.Major<10)throw new InvalidOperationException("需要 Windows 10 2004 (19041) 或更新版本");return info.Build;}
    static string NativeMsiExe(){return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows),Environment.Is64BitProcess?"System32":"Sysnative","msiexec.exe");}
    static string LogDirectory(){var path=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"TouchToys-UpgradeBackups","InstallerLogs");Directory.CreateDirectory(path);return path;}
    static string NewMsiLog(string operation){return Path.Combine(LogDirectory(),operation+"-"+DateTime.Now.ToString("yyyyMMdd-HHmmss")+"-"+Guid.NewGuid().ToString("N")+".log");}
    static string Arch(){ushort p,n;using(var self=Process.GetCurrentProcess())if(!IsWow64Process2(self.Handle,out p,out n))throw new InvalidOperationException("无法识别系统架构");return n==0xaa64?"arm64":n==0x8664?"x64":"unsupported";}
    static bool PackagedVersion(){return new PackageManager().FindPackagesForUser("","8CA9F71E.TouchToys_pjecw6hemym0y").Any(p=>p.Id.Name=="8CA9F71E.TouchToys"&&!p.IsResourcePackage&&!p.IsBundle);}
    static string ProgramFiles(){using(var k=RegistryKey.OpenBaseKey(RegistryHive.LocalMachine,RegistryView.Registry64))using(var s=k.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion"))return (string)s.GetValue("ProgramFilesDir");}
    static bool NativeBinary(string p){try{using(var f=File.OpenRead(p))using(var b=new BinaryReader(f)){if(b.ReadUInt16()!=0x5a4d)return false;f.Position=60;int off=b.ReadInt32();if(off<64||off>65536)return false;f.Position=off;return b.ReadUInt32()==0x4550&&b.ReadUInt16()==(EmbeddedArch=="arm64"?0xaa64:0x8664);}}catch{return false;}}
    static bool Framework(string sub,string file,bool native,bool resolver=false){try{foreach(var d in Directory.GetDirectories(Path.Combine(ProgramFiles(),"dotnet",sub))){Version v;if(!Version.TryParse(Path.GetFileName(d),out v)||(resolver?v.Major<8:v.Major!=8||v.Minor!=0||v<new Version(8,0,23)))continue;var p=Path.Combine(d,file);if(native?NativeBinary(p):File.Exists(p))return true;}}catch{}return false;}
    static bool RuntimeReady(){return Framework(@"shared\Microsoft.NETCore.App","coreclr.dll",true)&&Framework(@"shared\Microsoft.WindowsDesktop.App","System.Windows.Forms.dll",false)&&Framework(@"host\fxr","hostfxr.dll",true,true);}
    static readonly Version WinRuntimeMinimum=new Version(8000,946,1701,0);
    const string MicrosoftPublisher="CN=Microsoft Corporation, O=Microsoft Corporation, L=Redmond, S=Washington, C=US";
    static Version RuntimeVersion(Windows.ApplicationModel.Package p){var v=p.Id.Version;return new Version(v.Major,v.Minor,v.Build,v.Revision);}
    static bool NativeOrNeutral(Windows.ApplicationModel.Package p){return string.Equals(p.Id.Architecture.ToString(),EmbeddedArch,StringComparison.OrdinalIgnoreCase)||p.Id.Architecture.ToString()=="Neutral";}
    static bool SharedRuntimeReady(){
        if(!EmbeddedShared)return true;
        try{
            var pkgs=new PackageManager().FindPackagesForUser("").Where(p=>p.Id.Publisher==MicrosoftPublisher&&p.Status.VerifyIsOK()&&NativeOrNeutral(p)).ToArray();
            bool framework=pkgs.Any(p=>p.Id.Name=="Microsoft.WindowsAppRuntime.1.8"&&p.IsFramework&&string.Equals(p.Id.Architecture.ToString(),EmbeddedArch,StringComparison.OrdinalIgnoreCase)&&RuntimeVersion(p)>=WinRuntimeMinimum);
            bool main=pkgs.Any(p=>p.Id.Name=="MicrosoftCorporationII.WinAppRuntime.Main.1.8"&&RuntimeVersion(p)>=WinRuntimeMinimum);
            bool singleton=pkgs.Any(p=>p.Id.Name=="MicrosoftCorporationII.WinAppRuntime.Singleton"&&RuntimeVersion(p)>=WinRuntimeMinimum);
            // Windows 11 22H2+ has native dynamic dependency lifetime management.
            // Older supported systems require an architecture-matched DDLM.
            bool lifetime=OsBuild()>=22621||pkgs.Any(p=>p.Id.Name.StartsWith("Microsoft.WinAppRuntime.DDLM.",StringComparison.Ordinal)&&string.Equals(p.Id.Architecture.ToString(),EmbeddedArch,StringComparison.OrdinalIgnoreCase)&&RuntimeVersion(p).Major==WinRuntimeMinimum.Major&&RuntimeVersion(p)>=WinRuntimeMinimum);
            return framework&&main&&singleton&&lifetime;
        }catch{return false;}
    }
    static string SharedRuntimeLink(){return "https://aka.ms/windowsappsdk/1.8/1.8.260804001/windowsappruntimeinstall-"+EmbeddedArch+".exe";}
    static string RuntimeLink(){return "https://dotnet.microsoft.com/en-us/download/dotnet/thank-you/runtime-desktop-8.0.23-windows-"+EmbeddedArch+"-installer";}
    static string Hash(Stream s){using(var h=SHA256.Create())return BitConverter.ToString(h.ComputeHash(s)).Replace("-","");}
    static Stream Msi(){var s=typeof(DesktopSetup).Assembly.GetManifestResourceStream("TouchToys.Desktop.msi");if(s==null||s.Length!=EmbeddedSize||Hash(s)!=EmbeddedSha){if(s!=null)s.Dispose();throw new InvalidOperationException("安装包完整性校验失败");}s.Position=0;return s;}
    static void CheckPlatform(){if(Arch()!=EmbeddedArch)throw new InvalidOperationException("此安装包仅适用于 "+EmbeddedArch+" 设备");if(OsBuild()<19041)throw new InvalidOperationException("需要 Windows 10 2004 或更新版本");using(var h=RegistryKey.OpenBaseKey(RegistryHive.LocalMachine,RegistryView.Registry64))using(var k=h.OpenSubKey(@"SOFTWARE\Microsoft\Windows NT\CurrentVersion")){int build;if(k==null||!int.TryParse(k.GetValue("CurrentBuildNumber") as string,out build)||build<19041)throw new InvalidOperationException("无法确认 Windows 系统版本，未开始安装。");}if(!File.Exists(NativeMsiExe()))throw new InvalidOperationException("找不到原生 Windows Installer，未开始安装。");using(var s=Msi()){} }
    static bool IsRunning(){return new[]{"TouchToys","TouchToysCore","TouchToysNative"}.Any(n=>Process.GetProcessesByName(n).Any());}
    static int InstallFresh(IProgress<string> progress,string log){CheckPlatform();if(PackagedVersion())throw new InvalidOperationException("请先卸载已安装的 MSIX 版。设置已保留。");if(!RuntimeReady())throw new InvalidOperationException("需要 .NET 8 Desktop Runtime");if(!SharedRuntimeReady())throw new InvalidOperationException("需要 Windows App Runtime 1.8.11 或更新的 1.8 运行库");if(IsRunning())throw new InvalidOperationException("请先从托盘正常退出 TouchToys 和独立测试版本，再重试。");if(Directory.Exists(Root)&&InspectFolder(Root)!=FolderKind.Empty)throw new InvalidOperationException("新安装目录仍有旧文件，未改动。"); progress.Report("正在校验并提取安装文件…"); var path=Path.Combine(Path.GetTempPath(),"TouchToys-"+Guid.NewGuid().ToString("N")+".msi");try{using(var input=Msi())using(var f=new FileStream(path,FileMode.CreateNew,FileAccess.Write,FileShare.None)){input.CopyTo(f);f.Flush(true);}using(var f=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read)){if(Hash(f)!=EmbeddedSha)throw new InvalidOperationException("安装文件被更改");progress.Report("正在安装新版；等待 Windows Installer 完成…");return RunMsi("/i \""+path+"\" /qb REBOOT=ReallySuppress",log);}}finally{try{File.Delete(path);}catch{}}}    [STAThread] static int Main(string[] args){
        if(args.Length==1&&args[0]=="--check-only"){try{CheckPlatform();Console.WriteLine("CHECK_ONLY_PASS version="+Target+" arch="+EmbeddedArch+" os-build="+OsBuild()+" native-msiexec="+File.Exists(NativeMsiExe())+" runtime="+RuntimeReady()+" shared-runtime="+SharedRuntimeReady()+" msix="+PackagedVersion()+" old-folder="+InspectFolder(Root)+" old-msi="+RelatedProducts().Length);return 0;}catch(Exception e){Console.Error.WriteLine("CHECK_ONLY_FAIL "+e.Message);return 1;}}
        if(args.Length==1&&args[0]=="--check-only-fixture")return MigrationFixture();if(args.Length==3&&(args[0]=="--quarantine-old"||args[0]=="--restore-old"))return QuarantineEntry(args);if(args.Length!=0&&!(args.Length==1&&args[0]=="--check-only-ui"))return 2;
        Application.EnableVisualStyles(); Application.SetCompatibleTextRenderingDefault(false);
        using(var f=CreateSetupForm()){if(args.Length==1){var cancel=f.Controls.OfType<Button>().Single(b=>b.Text=="取消");typeof(Button).GetMethod("OnClick",BindingFlags.Instance|BindingFlags.NonPublic).Invoke(cancel,new object[]{EventArgs.Empty});if(!f.IsDisposed)throw new InvalidOperationException("cancel did not close");Console.WriteLine("CHECK_ONLY_UI_CANCEL_PASS");return 0;}Application.Run(f);return 0;}
    }
    static Form CreateSetupForm(){
        var f=new Form{Text=Title,StartPosition=FormStartPosition.CenterScreen,ClientSize=new Size(500,252),FormBorderStyle=FormBorderStyle.FixedDialog,MaximizeBox=false,MinimizeBox=false,AutoScaleMode=AutoScaleMode.Dpi};
        var label=new Label{Text="TouchToys "+Target+" ("+EmbeddedArch+")\\r\\nWindows 10 2004（19041）及以上",Left=20,Top=16,Width=460,Height=48};
        var install=new Button{Text="安装",Left=286,Top=200,Width=92,Height=32};var cancel=new Button{Text="取消",Left=386,Top=200,Width=92,Height=32};
        var state=new Label{Left=20,Top=70,Width=460,Height=72};var link=new LinkLabel{Left=20,Top=141,Width=458,Height=23,Visible=false,AutoEllipsis=true};var bar=new ProgressBar{Left=20,Top=171,Width=458,Height=16,Visible=false,Style=ProgressBarStyle.Marquee,MarqueeAnimationSpeed=25};
        f.Controls.AddRange(new Control[]{label,install,cancel,state,link,bar});f.CancelButton=cancel;f.AcceptButton=install;
        bool busy=false,canCancel=false;CancellationTokenSource cancellation=null;
        cancel.Click+=(o,e)=>{if(!busy)f.Close();else if(canCancel){cancellation.Cancel();state.Text="正在取消检查…";cancel.Enabled=false;}};
        f.FormClosing+=(o,e)=>{if(busy){e.Cancel=true;if(canCancel){cancellation.Cancel();state.Text="正在取消检查…";cancel.Enabled=false;}}};
        var progress=new Progress<string>(message=>{if(busy&&!(canCancel&&cancellation.IsCancellationRequested))state.Text=message;});
        install.Click+=async(o,e)=>{
            if(busy)return;busy=true;canCancel=true;cancellation=new CancellationTokenSource();install.Enabled=false;cancel.Enabled=true;bar.Visible=true;link.Visible=false;state.Text="正在检查系统和安装包…";
            bool done=false;string log=null;
            try{
                var token=cancellation.Token;
                var result=await Task.Run(()=>{
                    CheckPlatform();token.ThrowIfCancellationRequested();((IProgress<string>)progress).Report("正在检查运行库…");
                    if(!RuntimeReady())return Tuple.Create(1,(MigrationPlan)null);
                    if(!SharedRuntimeReady())return Tuple.Create(2,(MigrationPlan)null);
                    token.ThrowIfCancellationRequested();((IProgress<string>)progress).Report("正在检查旧安装…");
                    return Tuple.Create(0,Plan(progress,token));
                },token);
                token.ThrowIfCancellationRequested();
                if(result.Item1!=0){
                    state.Text=result.Item1==1?"缺少 .NET 8 Desktop Runtime 8.0.23 或更新版本。":"缺少 Windows App Runtime 1.8.11 或更新的 1.8 运行库。";
                    link.Text="下载微软官方运行库";link.Links.Clear();link.Links.Add(0,link.Text.Length,result.Item1==1?RuntimeLink():SharedRuntimeLink());link.Visible=true;return;
                }
                var plan=result.Item2;
                if(plan.HasOld&&MessageBox.Show(f,"检测到旧版 TouchToys。将正常退出并备份设置，卸载已注册旧版。旧式安装目录完整保留为恢复备份。若新安装失败，已卸载的注册版可能需原安装包重新安装。继续覆盖安装吗？",Title,MessageBoxButtons.YesNo,MessageBoxIcon.Warning,MessageBoxDefaultButton.Button2)!=DialogResult.Yes){state.Text="安装已取消，旧版未改动。";return;}
                token.ThrowIfCancellationRequested();canCancel=false;cancel.Enabled=false;state.Text="正在复核旧安装；当前阶段完成后可关闭。";log=NewMsiLog("install");
                int rc=await Task.Run(()=>MigrateAndInstall(plan,progress,log));
                done=rc==0||rc==3010;state.Text=rc==0?"安装完成。":rc==3010?"安装完成，Windows 提示需要重新启动。":rc==1602?"Windows Installer 已取消。":"安装未完成，Windows Installer 错误代码："+rc;
                if(!done&&File.Exists(log)){link.Text="打开 Windows Installer 日志";link.Links.Clear();link.Links.Add(0,link.Text.Length,log);link.Visible=true;}cancel.Text=done?"关闭":"取消";
            }catch(OperationCanceledException){state.Text="安装已取消，旧版未改动。";}
            catch(Exception ex){state.Text=ex.Message;if(log!=null&&File.Exists(log)){link.Text="打开 Windows Installer 日志";link.Links.Clear();link.Links.Add(0,link.Text.Length,log);link.Visible=true;}}
            finally{busy=false;canCancel=false;cancellation.Dispose();cancellation=null;bar.Visible=false;cancel.Enabled=true;install.Enabled=!done;}
        };
        link.LinkClicked+=(o,e)=>{try{var data=e.Link.LinkData as string;if(data==RuntimeLink()||data==SharedRuntimeLink()||data!=null&&Path.GetDirectoryName(data)==LogDirectory()&&File.Exists(data))Process.Start(new ProcessStartInfo(data){UseShellExecute=true});}catch(Exception ex){state.Text=ex.Message;}};
        return f;
    }
}
