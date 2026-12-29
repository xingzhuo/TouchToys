using System;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using System.Text;
using Windows.ApplicationModel;
using Windows.Management.Deployment;

static partial class Installer{

    static string Status(){
        var a=Arch(); CheckArchitecture(a); CheckRequirements(a); var old=Current(new PackageManager()); return Inspect(a,old);
    }
    static void Enrollment(X509Certificate2 cert,StoreName target,bool add){
        using(var store=new X509Store(target,StoreLocation.LocalMachine)){
            store.Open(OpenFlags.ReadWrite | OpenFlags.OpenExistingOnly);
            if(add)store.Add(cert);else store.Remove(cert);
        }
    }
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)]
    struct KeyProviderInfo{[MarshalAs(UnmanagedType.LPWStr)]public string Container,Provider; public uint Type,Flags,ParamCount; public IntPtr Params; public uint Spec;}
    [DllImport("crypt32.dll",SetLastError=true)] static extern bool CertSetCertificateContextProperty(IntPtr cert,uint property,uint flags,ref KeyProviderInfo value);
    static X509Certificate2 CreateSigningLeaf(CngKey key){
        using(var rsa=new RSACng(key)){
            var req=new CertificateRequest(new X500DistinguishedName(Publisher),rsa,HashAlgorithmName.SHA256,RSASignaturePadding.Pkcs1);
            req.CertificateExtensions.Add(new X509BasicConstraintsExtension(false,false,0,true));
            req.CertificateExtensions.Add(new X509KeyUsageExtension(X509KeyUsageFlags.DigitalSignature,true));
            req.CertificateExtensions.Add(new X509EnhancedKeyUsageExtension(new OidCollection{new Oid("1.3.6.1.5.5.7.3.3")},false));
                        var serial=new byte[16];
            using(var rng=RandomNumberGenerator.Create())rng.GetBytes(serial);
            serial[0]=(byte)((serial[0]&0x7f)|1);
            var cert=req.Create(new X500DistinguishedName(Publisher),X509SignatureGenerator.CreateForRSA(rsa,RSASignaturePadding.Pkcs1),DateTimeOffset.UtcNow.AddMinutes(-15),DateTimeOffset.UtcNow.AddYears(3),serial);
            if(key.IsEphemeral)return cert; // Synthetic probe: no persisted key provider to link.
            try{
                var provider=new KeyProviderInfo{Container=key.KeyName,Provider=key.Provider.Provider,Flags=key.IsMachineKey?0x20U:0U,Spec=0xffffffffU};
                if(!CertSetCertificateContextProperty(cert.Handle,2,0,ref provider))
                    throw new Win32Exception(Marshal.GetLastWin32Error());
                Need(cert.HasPrivateKey,"Windows 未能关联临时私钥。");
                return cert;
            }catch{cert.Dispose();throw;}
        }
    }
    static void ProfileCopy(string source,string dest, bool skipLogs){
        if(!Directory.Exists(source))return;
        Need((File.GetAttributes(source)&FileAttributes.ReparsePoint)==0,"设置目录是链接，拒绝自动备份。请联系支持。");
        Directory.CreateDirectory(dest);
        foreach(var file in Directory.EnumerateFiles(source)){
            if(skipLogs&&file.EndsWith(".log",StringComparison.OrdinalIgnoreCase))continue;
            Plain(file); File.Copy(file,Path.Combine(dest,Path.GetFileName(file)),false);
        }
        foreach(var sub in Directory.EnumerateDirectories(source)){
            if(skipLogs&&Eq(Path.GetFileName(sub),"Logs"))continue;
            ProfileCopy(sub,Path.Combine(dest,Path.GetFileName(sub)),skipLogs);
        }
    }
    static void Backup(string folder){
        string container=Path.Combine(Local,"Packages",Family);
        ProfileCopy(Path.Combine(Local,"TouchAssistant"),Path.Combine(folder,"Profile"),true);
        ProfileCopy(Path.Combine(container,"LocalState"),Path.Combine(folder,"LocalState"),false);
        ProfileCopy(Path.Combine(container,"RoamingState"),Path.Combine(folder,"RoamingState"),false);
        ProfileCopy(Path.Combine(container,@"LocalCache\Local\TouchAssistant"),Path.Combine(folder,"VirtualProfile"),true);
    }
    static string PackageName(Package p){return p==null?"":p.Id.FullName;}
    static void StopIfUnsafe(Package old){
        if(old!=null){
            Need(Ver(old)!=Target,"已安装相同版本 "+Target+"。Windows 不允许替换同版本、内容不同的软件包。请先备份设置后卸载旧版，再运行本安装程序。此安装程序没有修改旧版或证书。");
            Need(Ver(old)<Target,"已安装较新版本，不会降级。");
        }
    }
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)] struct NativeVersion{
        public uint Size,Major,Minor,Build,Platform;
        [MarshalAs(UnmanagedType.ByValTStr,SizeConst=128)] public string Comment;
    }
    [DllImport("ntdll.dll",CharSet=CharSet.Unicode)] static extern int RtlGetVersion(ref NativeVersion v);
    static void CheckOs(){
        var v=new NativeVersion();v.Size=(uint)Marshal.SizeOf(typeof(NativeVersion));
        Need(RtlGetVersion(ref v)==0&&v.Major>=10&&v.Build>=MinimumWindowsBuild,"需要 "+MinimumWindowsRelease+"（内部版本 "+MinimumWindowsBuild+"）或更高版本。");
    }
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode)] static extern int GetPackageFullName(IntPtr process,ref int size,StringBuilder result);
    [DllImport("advapi32.dll",SetLastError=true)] static extern bool OpenProcessToken(IntPtr process,uint access,out IntPtr token);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    static void RequestGracefulExit(Package p){
        var full=p.Id.FullName;int session;using(var me=Process.GetCurrentProcess())session=me.SessionId;
        foreach(var name in new[]{"TouchToys","TouchToysCore","TouchToysNative","TouchToysNativeManual","TouchToysTabletVolumeHelper"})
        foreach(var proc in Process.GetProcessesByName(name))
        using(proc){
            try{
                if(proc.HasExited||proc.SessionId!=session)continue;
                int len=0;IntPtr handle=proc.Handle;
                if(GetPackageFullName(handle,ref len,null)!=122||len<=0||len>512)continue;
                var buffer=new StringBuilder(len);
                if(GetPackageFullName(handle,ref len,buffer)!=0||buffer.ToString()!=full)continue;
                IntPtr token;
                if(!OpenProcessToken(handle,8,out token))continue;
                try{using(var who=new System.Security.Principal.WindowsIdentity(token))if(who.User.Value!=Sid)continue;}
                finally{CloseHandle(token);}
                var sig="Local\\TouchToys.InstallerExit.v1."+proc.Id+"."+proc.StartTime.ToFileTimeUtc();
                using(var ev=EventWaitHandle.OpenExisting(sig,System.Security.AccessControl.EventWaitHandleRights.Modify)){
                    if(ev.Set())proc.WaitForExit(8000);
                }
            }catch(WaitHandleCannotBeOpenedException){}catch(UnauthorizedAccessException){}catch(Win32Exception){}catch(InvalidOperationException){}
        }
    }
    static bool CanRemoveTrustAfterFailure(PackageManager manager,string pin){
        try{
            // Refuse to remove trust when another user or a staged registration might be using our signed package.
            foreach(var existing in manager.FindPackages(Family)){
                if(existing.IsResourcePackage||existing.IsBundle||Ver(existing)!=Target)continue;
                var folder=existing.InstalledLocation.Path;
                if(String.IsNullOrWhiteSpace(folder))return false;
                string signedPin=Path.Combine(folder,"local-signer.sha256");
                if(!File.Exists(signedPin)){
                    if(existing.Id.Name==Identity)return false; // Missing/inaccessible evidence is not a safe cleanup signal.
                    continue;
                }
                Plain(signedPin);
                if(File.ReadAllText(signedPin,Encoding.ASCII)==pin)return false;
            }
            return true;
        }catch{return false;}
    }
    static string Install(bool useCache,Action<StepProgress> progress){
        Need(IsAdmin,"Windows 未授予管理员权限。");
        CheckOs();
        var arch=Arch(); var manager=new PackageManager(); var old=Current(manager);
        CheckArchitecture(arch);CheckRequirements(arch);StopIfUnsafe(old);Inspect(arch,old,useCache);
        using(var mutex=new Mutex(false,"Local\\TouchToys.Reinstall.v1")){
            bool acquired=false;
            string secure=null,backup=null,keyName=null,pin=null;
            X509Certificate2 leaf=null,publicOnly=null;
            CngKey key=null;
            bool addedRoot=false,addedPeer=false,deploymentStarted=false;
            var cleanupWarnings=new StringBuilder();
            string result=null,phase="准备安装";
            Exception failure=null;
            var plan=new InstallationPlan(old!=null); Action<InstallPhase> step=item=>{var stageProgress=plan.At(item);phase=stageProgress.Message;progress(stageProgress);};
            try{
                try{acquired=mutex.WaitOne(0);}catch(AbandonedMutexException){acquired=true;}
                Need(acquired,"另一个 TouchToys 安装程序正在运行。");
                step(InstallPhase.Extract);
                secure=SecureDir(ProgramFiles,"TouchToys-Setup-");
                string copy=Path.Combine(secure,arch+"-payload.zip");
                using(var payload=Payload(arch))using(var file=new FileStream(copy,FileMode.CreateNew,FileAccess.Write,FileShare.None))payload.CopyTo(file);
                Need(Hash(copy)==Pinned(arch),"载荷在复制到受保护目录前发生变化。");
                var stage=Path.Combine(secure,"payload");Directory.CreateDirectory(stage);
                using(var z=ZipFile.OpenRead(copy))ValidateZip(z,arch,stage);

                step(InstallPhase.Tools);
                var sdk=Path.Combine(secure,"sdk");ResolveSdk(secure,sdk,arch,useCache);
                Need(PackageName(old)==PackageName(Current(manager)),"系统登记的版本已变更，安装停止。");
                if(old!=null){
                    step(InstallPhase.Backup);
                    RequestGracefulExit(old);
                    backup=SecureDir(ProgramFiles,"TouchToys-Backup-");
                    Backup(backup);
                }
                step(InstallPhase.Certificate);
                keyName="TouchToysSetup-"+Guid.NewGuid().ToString("N");
                var opt=new CngKeyCreationParameters{Provider=CngProvider.MicrosoftSoftwareKeyStorageProvider,
                    KeyCreationOptions=CngKeyCreationOptions.MachineKey,KeyUsage=CngKeyUsages.Signing,ExportPolicy=CngExportPolicies.None};
                opt.Parameters.Add(new CngProperty("Length",BitConverter.GetBytes(3072),CngPropertyOptions.None));
                key=CngKey.Create(CngAlgorithm.Rsa,keyName,opt);
                leaf=CreateSigningLeaf(key);
                Need(leaf.HasPrivateKey&&leaf.Subject==Publisher,"本机证书与发布者不一致。");
                Enrollment(leaf,StoreName.My,true);
                pin=Hash(leaf.RawData);
                string msix=Path.Combine(secure,"TouchToys-"+Target+"-"+arch+".msix");
                step(InstallPhase.Signing);
                foreach(var role in Roles){Plain(Path.Combine(stage,role));RunTool(sdk,"signtool.exe","sign","/sm","/s","My","/sha1",leaf.Thumbprint,"/fd","SHA256",Path.Combine(stage,role));}
                File.WriteAllText(Path.Combine(stage,"local-signer.sha256"),pin,Encoding.ASCII);
                RunTool(sdk,"makeappx.exe","pack","/h","SHA256","/d",stage,"/p",msix);
                RunTool(sdk,"signtool.exe","sign","/sm","/s","My","/sha1",leaf.Thumbprint,"/fd","SHA256",msix);
                step(InstallPhase.Trust);
                publicOnly=new X509Certificate2(leaf.RawData);
                Enrollment(publicOnly,StoreName.Root,true);addedRoot=true;
                Enrollment(publicOnly,StoreName.TrustedPeople,true);addedPeer=true;
                foreach(var role in Roles)VerifySigner(Path.Combine(stage,role),pin);
                RunTool(sdk,"signtool.exe","verify","/pa",msix);
                Need(PackageName(old)==PackageName(Current(manager)),"系统登记的版本已变更，安装停止。");
                step(InstallPhase.Deploy);
                var opts=old==null?DeploymentOptions.None:DeploymentOptions.ForceApplicationShutdown;
                deploymentStarted=true;
                var op=manager.AddPackageAsync(new Uri(msix),null,opts);
                try{
                    var deployment=op.AsTask(new InlineProgress<DeploymentProgress>(value=>{if(value.state==DeploymentProgressState.Processing&&value.percentage<=100)progress(plan.At(InstallPhase.Deploy,(int)value.percentage));})).GetAwaiter().GetResult();
                    Need(deployment.ExtendedErrorCode==null,"Windows 部署失败："+deployment.ErrorText+"；活动 ID："+deployment.ActivityId);
                }catch(Exception){
                    try{
                        var dr=op.GetResults();
                        if(dr!=null&&!String.IsNullOrWhiteSpace(dr.ErrorText))
                            throw new InvalidOperationException(dr.ErrorText+"；活动 ID："+dr.ActivityId);
                    }catch(COMException){}
                    throw;
                }
                step(InstallPhase.Verify);
                var installed=Current(manager);
                Need(installed!=null&&Ver(installed)==Target&&Eq(installed.Id.Architecture.ToString(),arch)&&installed.Status.VerifyIsOK(),"Windows 登记的应用版本、架构或状态不匹配。");
                string location=installed.InstalledLocation.Path;
                string expected=Path.Combine(ProgramFiles,"WindowsApps",installed.Id.FullName);
                Need(Eq(location,expected),"应用未安装到预期的 WindowsApps 路径。");
                var signer=Path.Combine(location,"local-signer.sha256");Plain(signer);
                Need(File.ReadAllText(signer,Encoding.ASCII)==pin,"已安装签名固定值不匹配。");
                foreach(var role in Roles){
                    var installedRole=Path.Combine(location,role);Plain(installedRole);
                    Need(Hash(installedRole)==Hash(Path.Combine(stage,role)),"已安装程序和签名安装包不匹配："+role);
                    VerifySigner(installedRole,pin);
                }
                result=""; // The UI already shows completion; only backup location/warnings need detail.
            }catch(Exception e){failure=new InvalidOperationException(phase+"："+e.Message+" (0x"+e.HResult.ToString("X8")+")",e);}
            finally{
                // A presentation callback must never prevent cleanup.
                try{progress(plan.At(InstallPhase.Cleanup));}catch(Exception){}
                bool mayRemove=!deploymentStarted||(failure!=null&&pin!=null&&CanRemoveTrustAfterFailure(manager,pin));
                if(failure!=null&&deploymentStarted&&!mayRemove&&(addedPeer||addedRoot))
                    cleanupWarnings.AppendLine("无法确认 Windows 是否保留已签应用；为避免破坏登记，保留了本次证书信任。证书指纹："+leaf.Thumbprint);
                if(mayRemove&&publicOnly!=null){
                    if(addedPeer)try{Enrollment(publicOnly,StoreName.TrustedPeople,false);}catch(Exception){cleanupWarnings.AppendLine("未能移除本次添加的 TrustedPeople 公钥。");}
                    if(addedRoot)try{Enrollment(publicOnly,StoreName.Root,false);}catch(Exception){cleanupWarnings.AppendLine("未能移除本次添加的 Root 公钥。");}
                }
                if(publicOnly!=null)publicOnly.Dispose();
                if(leaf!=null){
                    try{Enrollment(leaf,StoreName.My,false);}catch(Exception){cleanupWarnings.AppendLine("未能清理临时签名证书。");}
                    leaf.Dispose();
                }
                if(key!=null){
                    try{key.Delete();}catch(Exception){cleanupWarnings.AppendLine("未能删除本次生成的临时私钥："+keyName);}
                    key.Dispose();
                }
                if(secure!=null)try{Directory.Delete(secure,true);}catch(Exception){cleanupWarnings.AppendLine("保留了受保护的安装目录："+secure);}
                if(acquired)mutex.ReleaseMutex();
            }
            string extra=(backup==null?"":"\r\n设置备份："+backup)+(cleanupWarnings.Length==0?"":"\r\n"+cleanupWarnings);
            if(failure!=null)throw new InvalidOperationException(failure.Message+extra,failure);
            return result+extra;
        }
    }
}
