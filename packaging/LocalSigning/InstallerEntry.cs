using System;
using System.ComponentModel;
using System.Diagnostics;
using System.Drawing;
using System.Linq;
using System.Threading.Tasks;
using System.Windows.Forms;
using Windows.Management.Deployment;

static partial class Installer
{
    // The package minimum and preflight use the same value; the LTSC build is not a hardware acceptance claim.
    const uint MinimumWindowsBuild=19041;
    const string MinimumWindowsRelease="Windows 10 2004";
    static string SystemSupportText(){
        return "适用系统："+MinimumWindowsRelease+"（"+MinimumWindowsBuild+"）及以上 / Windows 11\r\n"+
            "Windows 10 LTSC 2021（19044）满足最低内部版本要求，尚未经实机验收。";
    }
    static string ConsentText(bool useCache,bool upgrading){
        var text="安装需要在本机生成仅用于代码签名的 TouchToys 证书，签署程序并将公钥加入本机的受信任的根证书颁发机构和受信任人存储。安装结束后会删除临时私钥。";
        if(!useCache)text+="\r\n\r\n本机缺少签名工具缓存；还需从微软官方 NuGet（api.nuget.org 或其 Azure 中国镜像）下载签名工具，并验证每个工具的固定校验值及签名。";
        if(upgrading)text+="\r\n\r\n将尝试关闭旧版并备份设置，再由 Windows 升级。";
        return text+"\r\n\r\n是否同意并继续安装？选“否”不会创建证书、下载工具或安装应用。";
    }
    enum InstallPhase { Extract, Tools, Backup, Certificate, Signing, Trust, Deploy, Verify, Cleanup }
    sealed class StepProgress {
        public readonly InstallPhase Phase;
        public readonly int Number,Total;
        public readonly string Message;
        // This is a percentage reported by the Windows deployment operation, not by an estimate.
        public readonly int? WindowsPercentage;
        public StepProgress(InstallPhase phase,int number,int total,string message,int? percentage=null){
            Phase=phase;Number=number;Total=total;Message=message;WindowsPercentage=percentage;
        }
        public string Caption {
            get{return "阶段 "+Number+" / "+Total+"："+Message+
                (WindowsPercentage.HasValue?"（Windows 部署 "+WindowsPercentage.Value+"%）":"…");}
        }
    }
    sealed class InstallationPlan {
        readonly InstallPhase[] phases;
        public int Total {get{return phases.Length;}}
        public InstallationPlan(bool upgrading){
            phases=new[]{InstallPhase.Extract,InstallPhase.Tools,InstallPhase.Backup,InstallPhase.Certificate,
                InstallPhase.Signing,InstallPhase.Trust,InstallPhase.Deploy,InstallPhase.Verify,InstallPhase.Cleanup}
                .Where(x=>x!=InstallPhase.Backup||upgrading).ToArray();
        }
        public StepProgress At(InstallPhase phase,int? windowsPercentage=null){
            int index=Array.IndexOf(phases,phase);
            if(index<0)throw new InvalidOperationException("Unexpected installer stage.");
            if(windowsPercentage.HasValue&&(phase!=InstallPhase.Deploy||windowsPercentage<0||windowsPercentage>100))
                windowsPercentage=null;
            string label;
            switch(phase){
                case InstallPhase.Extract:label="校验并准备安装文件";break;
                case InstallPhase.Tools:label="准备并校验签名工具";break;
                case InstallPhase.Backup:label="退出旧版并备份设置";break;
                case InstallPhase.Certificate:label="生成本机签名证书";break;
                case InstallPhase.Signing:label="签名并生成安装包";break;
                case InstallPhase.Trust:label="添加已同意的证书信任并验证签名";break;
                case InstallPhase.Deploy:label="由 Windows 安装 TouchToys";break;
                case InstallPhase.Verify:label="核对已安装版本与签名";break;
                case InstallPhase.Cleanup:label="清理临时安装文件及私钥";break;
                default:throw new InvalidOperationException("Unknown installer stage.");
            }
            return new StepProgress(phase,index+1,phases.Length,label,windowsPercentage);
        }
    }
    sealed class InlineProgress<T>:IProgress<T>{
        readonly Action<T> publish;
        public InlineProgress(Action<T> callback){publish=callback;}
        public void Report(T value){publish(value);}
    }

    [STAThread] static int Main(string[] args){
        if(args.Length==1&&args[0]=="--check-only"){
            try{CheckOs();using(var output=new System.IO.StreamWriter(Console.OpenStandardOutput(),new System.Text.UTF8Encoding(false)))output.WriteLine(Status());return 0;}
            catch(Exception e){using(var error=new System.IO.StreamWriter(Console.OpenStandardError(),new System.Text.UTF8Encoding(false)))error.WriteLine("CHECK_ONLY_FAIL "+e.Message+" HRESULT=0x"+e.HResult.ToString("X8"));return 1;}
        }
        Application.EnableVisualStyles();Application.SetCompatibleTextRenderingDefault(false);
        if(args.Length!=0){
            if(args.Length!=2||args[0]!="--elevated"||!IsAdmin||args[1]!=Sid){
                MessageBox.Show("请使用启动安装时的同一 Windows 帐号批准管理员权限。未修改应用或证书。",Title,MessageBoxButtons.OK,MessageBoxIcon.Warning);return 5;
            }
        }
        // The normal no-argument entry point is also the updater entry point; elevation is requested here only.
        using(var window=new SetupWindow(args.Length!=0)){Application.Run(window);return window.ExitCode;}
    }
    sealed class SetupWindow:Form{
        readonly Label version=new Label{AutoSize=true,Dock=DockStyle.Fill,Name="Version"};
        readonly Label systems=new Label{AutoSize=true,Dock=DockStyle.Fill,Name="SupportedSystems"};
        readonly Label status=new Label{AutoSize=true,Dock=DockStyle.Fill,Name="Status",Text="等待安装"};
        readonly RichTextBox details=new RichTextBox{Dock=DockStyle.Fill,Multiline=true,ReadOnly=true,ScrollBars=RichTextBoxScrollBars.Vertical,Visible=false,Name="Details",DetectUrls=true};
        readonly ProgressBar indicator=new ProgressBar{Dock=DockStyle.Fill,Height=18,Minimum=0,Maximum=100,Name="InstallProgress"};
        readonly Button go=new Button{Text="安装",AutoSize=true,Name="Install"};
        readonly Button cancel=new Button{Text="取消",AutoSize=true,Name="Cancel"};
        readonly TableLayoutPanel rows=new TableLayoutPanel{Dock=DockStyle.Fill,ColumnCount=1,RowCount=6};
        bool busy,finished;
        int latestStage,attemptGeneration;
        public int ExitCode=1223;
        public SetupWindow(bool start){
            Text=Title;Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath);FormBorderStyle=FormBorderStyle.FixedDialog;MaximizeBox=false;MinimizeBox=true;
            StartPosition=FormStartPosition.CenterScreen;ClientSize=new Size(570,220);AutoScaleMode=AutoScaleMode.Font;Padding=new Padding(20);
            version.Text="版本："+Target+"  ·  "+EmbeddedArch.ToUpperInvariant();
            version.Font=new Font(Font,FontStyle.Bold);
            systems.Text=SystemSupportText();
            var buttons=new FlowLayoutPanel{Dock=DockStyle.Fill,FlowDirection=FlowDirection.RightToLeft,AutoSize=true,WrapContents=false};
            buttons.Controls.Add(cancel);buttons.Controls.Add(go);
            rows.ColumnStyles.Add(new ColumnStyle(SizeType.Percent,100));
            rows.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            rows.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            rows.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            rows.RowStyles.Add(new RowStyle(SizeType.Absolute,22));
            rows.RowStyles.Add(new RowStyle(SizeType.Percent,100));
            rows.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            rows.Controls.Add(version,0,0);rows.Controls.Add(systems,0,1);rows.Controls.Add(status,0,2);
            rows.Controls.Add(indicator,0,3);rows.Controls.Add(details,0,4);rows.Controls.Add(buttons,0,5);
            foreach(Control c in new Control[]{version,systems,status})c.Margin=new Padding(0,0,0,8);
            indicator.Margin=new Padding(0,1,0,3);details.Margin=new Padding(0,5,0,5);
            Controls.Add(rows);
            details.LinkClicked+=(o,e)=>{var a=EmbeddedArch;if(!IsAdmin&&(e.LinkText==DotNetDownload(a)||e.LinkText==WinRuntimeDownload(a)||e.LinkText=="https://dotnet.microsoft.com/zh-cn/download/dotnet/8.0"||e.LinkText==SdkHelpLink||e.LinkText==SdkUri||e.LinkText==SdkChinaUri))try{Process.Start(new ProcessStartInfo(e.LinkText){UseShellExecute=true});}catch(Exception ex){status.Text=ex.Message;}};
            AcceptButton=go;CancelButton=cancel;
            go.Click+=async (o,e)=>{if(finished)Close();else await Begin();};
            cancel.Click+=(o,e)=>{if(!busy)Close();};
            FormClosing+=(o,e)=>{if(busy)e.Cancel=true;};
            if(start)Shown+=async (o,e)=>await Begin();
        }
        void SetBusy(bool running){
            busy=running;go.Enabled=!running;cancel.Enabled=!running&&!finished;UseWaitCursor=running;
        }
        void Marquee(string caption){
            status.Text=caption;indicator.Style=ProgressBarStyle.Marquee;indicator.MarqueeAnimationSpeed=35;
        }
        void FillBar(int value){
            indicator.MarqueeAnimationSpeed=0;indicator.Style=ProgressBarStyle.Continuous;indicator.Value=value;
        }
        void ApplyProgress(StepProgress p){
            if(!busy||finished||p.Number<latestStage)return;
            latestStage=p.Number;
            if(p.WindowsPercentage.HasValue){status.Text=p.Caption;FillBar(p.WindowsPercentage.Value);}
            else Marquee(p.Caption);
        }
        void ShowDetails(string text){
            details.Text=text;details.Visible=!String.IsNullOrEmpty(text);
            if(details.Visible&&ClientSize.Height<315)ClientSize=new Size(ClientSize.Width,315);
        }
        void ShowError(Exception e){
            status.Text="安装未完成";FillBar(0);ShowDetails(e.Message);ExitCode=IsSdkError(e)?SdkFailureCode:1;go.Text="重试";cancel.Text="关闭";
        }
        void ShowCancelled(string message){
            ExitCode=1223;status.Text=message;FillBar(0);ShowDetails(null);
        }
        void ShowSuccess(string report){
            ExitCode=0;finished=true;status.Text="安装完成";FillBar(100);ShowDetails(report.Trim());
            go.Text="完成";cancel.Visible=false;
        }
        sealed class Preflight {
            public readonly bool UseCache,Upgrading;
            public Preflight(bool useCache,bool upgrading){UseCache=useCache;Upgrading=upgrading;}
        }
        async Task Begin(){
            if(busy||finished)return;
            int attempt=++attemptGeneration;latestStage=0;ShowDetails(null);SetBusy(true);
            try{
                Marquee("正在验证安装文件…");
                var plan=await Task.Run(()=>{
                    CheckOs();var arch=Arch();CheckArchitecture(arch);CheckRequirements(arch);
                    var old=Current(new PackageManager());StopIfUnsafe(old);
                    bool c=CachePresent(arch);Inspect(arch,old,c);return new Preflight(c,old!=null);
                });
                if(!IsAdmin){
                    var account=Sid;var location=Application.ExecutablePath;
                    Marquee("等待 Windows 管理员权限与安装结果…");
                    ExitCode=await Task.Run(()=>{
                        using(var p=Process.Start(new ProcessStartInfo(location,"--elevated "+account){Verb="runas",UseShellExecute=true,WorkingDirectory=Home})){
                            p.WaitForExit();return p.ExitCode;
                        }
                    });
                    // The elevated window owns the final result and its close button. Do not display a second result prompt.
                    if(ExitCode==0){SetBusy(false);Close();}
                    else if(ExitCode==1223)ShowCancelled("已取消安装");
                    else if(ExitCode==SdkFailureCode){status.Text="签名工具未取得，安装未完成";FillBar(0);ShowDetails(SdkHelp());go.Text="重试";}
                    else{status.Text="安装未完成";FillBar(0);go.Text="重试";}
                    return;
                }
                status.Text="等待安装授权";FillBar(0);
                // One affirmative authorization covers the explicit certificate actions and, when necessary,
                // the official tool download. No action has taken place before this confirmation.
                if(!Consent(this,ConsentText(plan.UseCache,plan.Upgrading))){ShowCancelled("已取消安装");return;}
                Marquee("正在验证安装文件…");
                IProgress<StepProgress> pstatus=new Progress<StepProgress>(p=>{if(attempt==attemptGeneration)ApplyProgress(p);});
                string report=await Task.Run(()=>Install(plan.UseCache,pstatus.Report));
                ShowSuccess(report);
            }catch(Win32Exception e){
                if(e.NativeErrorCode==1223)ShowCancelled("管理员授权已取消");
                else ShowError(e);
            }catch(Exception e){ShowError(e);}
            finally{if(!IsDisposed)SetBusy(false);}
        }
    }
}
