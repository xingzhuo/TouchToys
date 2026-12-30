using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Security.Principal;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using System.Xml;
using System.Xml.Linq;
using Windows.ApplicationModel;
using Windows.Management.Deployment;

[assembly:TargetFramework(".NETFramework,Version=v4.8")]
[assembly:System.Reflection.AssemblyTitle("TouchToys 安装程序")]
[assembly:System.Reflection.AssemblyVersion("0.8.55.3")]

static partial class Installer
{
    const string Identity = "8CA9F71E.TouchToys";
    const string Family = Identity + "_pjecw6hemym0y";
    const string Publisher = "CN=EC599339-544B-4974-8858-9D05DF6EEFC5";
    const string SdkUri = "https://api.nuget.org/v3-flatcontainer/microsoft.windows.sdk.buildtools/10.0.26100.4654/microsoft.windows.sdk.buildtools.10.0.26100.4654.nupkg";
    const string SdkChinaUri = "https://nuget.azure.cn/v3-flatcontainer/microsoft.windows.sdk.buildtools/10.0.26100.4654/microsoft.windows.sdk.buildtools.10.0.26100.4654.nupkg";
    const string SdkSha = "5F5783658A200F83EA2ADDFD406E2303A901B27AD7C49B0347C34AEFCC21883D";
    const string Title = "TouchToys 安装程序";
    static readonly Version Target = typeof(Installer).Assembly.GetName().Version;
    static readonly string[] Roles = {"TouchToys.exe","TouchToysCore.exe","TouchToysWinUIBridge.dll","TouchToysPanelGlassBridge.dll"};
    static readonly string[] ToolBinaries={"makeappx.exe","signtool.exe","appxpackaging.dll","appxsip.dll","mssign32.dll","msisip.dll","opcservices.dll","wintrust.dll"};
    static readonly string[] ToolSidecars={"Microsoft.Windows.Build.Appx.AppxPackaging.dll.manifest","Microsoft.Windows.Build.Appx.AppxSip.dll.manifest","Microsoft.Windows.Build.Appx.OpcServices.dll.manifest","Microsoft.Windows.Build.Signing.mssign32.dll.manifest","Microsoft.Windows.Build.Signing.wintrust.dll.manifest","signtool.exe.manifest"};
    static readonly string Home=AppDomain.CurrentDomain.BaseDirectory;
    static readonly string Local=Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        static readonly string ProgramFiles=NativeProgramFiles();
    static string NativeProgramFiles(){
        using(var key=Microsoft.Win32.RegistryKey.OpenBaseKey(Microsoft.Win32.RegistryHive.LocalMachine,Microsoft.Win32.RegistryView.Registry64))
        using(var version=key.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion",false)){
            var native=version==null?null:version.GetValue("ProgramFilesDir") as string;
            return String.IsNullOrWhiteSpace(native)?Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles):native;
        }
    }
    static string Sid {get{using(var w=WindowsIdentity.GetCurrent())return w.User.Value;}}
    static bool IsAdmin {get{using(var w=WindowsIdentity.GetCurrent())return new WindowsPrincipal(w).IsInRole(WindowsBuiltInRole.Administrator);}}
    static void Need(bool value,string error){if(!value)throw new InvalidOperationException(error);}
    static string Hash(Stream s){using(var d=SHA256.Create())return BitConverter.ToString(d.ComputeHash(s)).Replace("-","");}
    static string Hash(string path){using(var s=File.OpenRead(path))return Hash(s);}
    static string Hash(byte[] data){using(var s=new MemoryStream(data))return Hash(s);}
    static bool Eq(string a,string b){return String.Equals(a,b,StringComparison.OrdinalIgnoreCase);}
    static bool Consent(IWin32Window owner,string message){return MessageBox.Show(owner,message,Title,MessageBoxButtons.YesNo,MessageBoxIcon.Warning,MessageBoxDefaultButton.Button2)==DialogResult.Yes;}
    static void Plain(string path){
        var a=File.GetAttributes(path);
        Need((a&(FileAttributes.ReparsePoint|FileAttributes.Directory))==0,"文件不是普通文件："+Path.GetFileName(path));
    }
    [DllImport("kernel32.dll",SetLastError=true)] static extern bool IsWow64Process2(IntPtr p,out ushort process,out ushort native);
    static string Arch(){
        ushort p,n;
        using(var self=Process.GetCurrentProcess())Need(IsWow64Process2(self.Handle,out p,out n),"无法识别设备架构。");
        if(n==0xaa64)return "arm64";
        if(n==0x8664)return "x64";
        throw new InvalidOperationException("仅支持 x64 和 ARM64 的 Windows。");
    }
    static Version Ver(Package p){var x=p.Id.Version;return new Version(x.Major,x.Minor,x.Build,x.Revision);}
    static Package Current(PackageManager mgr){
        var list=mgr.FindPackagesForUser(Sid,Family).Where(p=>!p.IsBundle&&!p.IsResourcePackage&&p.Id.Name==Identity&&p.Id.Publisher==Publisher).ToArray();
        Need(list.Length<=1,"当前账号有多条 TouchToys 应用登记。请联系支持，不会自动删除。");
        return list.SingleOrDefault();
    }
    static void CheckArchitecture(string arch){
        Need(Eq(arch,EmbeddedArch),"此安装程序仅适用于 "+EmbeddedArch+" 设备。请下载与设备架构匹配的安装程序（当前设备："+arch+"）。");
    }
    static Stream Payload(string arch){
        CheckArchitecture(arch);
        var stream=System.Reflection.Assembly.GetExecutingAssembly().GetManifestResourceStream("TouchToys.Payload.zip");
        Need(stream!=null&&stream.CanSeek&&stream.Length>0&&stream.Length<1500000000,"安装程序缺少完整嵌入的应用数据。");
        return stream;
    }
    static string Pinned(string arch){CheckArchitecture(arch);return EmbeddedSha;}
    const string WinRuntimeName="Microsoft.WindowsAppRuntime.1.8";
    const string WinRuntimePublisher="CN=Microsoft Corporation, O=Microsoft Corporation, L=Redmond, S=Washington, C=US";
    static readonly Version WinRuntimeMinimum=new Version(8000,946,1701,0),DotNetMinimum=new Version(8,0,23);
    static string DotNetDownload(string arch){return "https://dotnet.microsoft.com/en-us/download/dotnet/thank-you/runtime-desktop-8.0.23-windows-"+arch+"-installer";}
    static string WinRuntimeDownload(string arch){return "https://aka.ms/windowsappsdk/1.8/1.8.260804001/windowsappruntimeinstall-"+arch+".exe";}
    static bool NativeBinary(string path,string arch){
        try{
            Plain(path);using(var f=File.OpenRead(path))using(var b=new BinaryReader(f)){
                if(b.ReadUInt16()!=0x5a4d)return false;f.Position=60;int off=b.ReadInt32();
                if(off<64||off>65536)return false;f.Position=off;
                return b.ReadUInt32()==0x4550&&b.ReadUInt16()==(arch=="arm64"?0xaa64:0x8664);
            }
        }catch{return false;}
    }
    static bool VersionPresent(string root,string relative,string requiredFile,string arch,bool native,bool hostResolver=false){
        try{
            var folder=Path.Combine(root,relative);
            if(!Directory.Exists(folder))return false;
            foreach(var candidate in Directory.EnumerateDirectories(folder)){
                Version v;
                if(!Version.TryParse(Path.GetFileName(candidate),out v)||(hostResolver?v.Major<8:(v.Major!=8||v.Minor!=0||v<DotNetMinimum)))continue;
                var file=Path.Combine(candidate,requiredFile);
                if(native?NativeBinary(file,arch):File.Exists(file))return true;
            }
        }catch{}
        return false;
    }
    static bool DesktopRuntimePresent(string arch){
        // On Windows on Arm, even the x86 bootstrap checks the machine-native Program Files registry view.
        var root=Path.Combine(ProgramFiles,"dotnet");
        return VersionPresent(root,@"shared\Microsoft.NETCore.App","coreclr.dll",arch,true)&&
               VersionPresent(root,@"shared\Microsoft.WindowsDesktop.App","System.Windows.Forms.dll",arch,false)&&
               NativeBinary(Path.Combine(root,"dotnet.exe"),arch)&&
               VersionPresent(root,@"host\fxr","hostfxr.dll",arch,true,true);
    }
    static bool WindowsRuntimePresent(string arch){
        try{
            return new PackageManager().FindPackagesForUser(Sid,WinRuntimeName+"_8wekyb3d8bbwe").Any(p=>
                p.IsFramework&&p.Id.Name==WinRuntimeName&&p.Id.Publisher==WinRuntimePublisher&&
                Eq(p.Id.Architecture.ToString(),arch)&&Ver(p)>=WinRuntimeMinimum&&p.Status.VerifyIsOK());
        }catch{return false;}
    }
    static string MissingRequirements(string arch){
        if(!EmbeddedLean)return null;
        return FormatMissingRequirements(arch,DesktopRuntimePresent(arch),WindowsRuntimePresent(arch));
    }
    static string FormatMissingRequirements(string arch,bool desktopReady,bool windowsReady){
        var missing=new List<string>();
        if(!desktopReady)missing.Add(".NET 8 Desktop Runtime 8.0.23 或更新 8.0.x（"+arch+"）\r\n"+DotNetDownload(arch)+"\r\n推荐最新 8.0.x 安全补丁：https://dotnet.microsoft.com/zh-cn/download/dotnet/8.0");
        if(!windowsReady)missing.Add("Windows App Runtime 1.8.11 或更新 1.8.x（"+arch+"）\r\n"+WinRuntimeDownload(arch));
        return missing.Count==0?null:"请先安装缺少的微软运行时，再重试：\r\n\r\n"+String.Join("\r\n\r\n",missing);
    }
    static void CheckRequirements(string arch){string missing=MissingRequirements(arch);Need(missing==null,missing);}
    static string LocalSdkArchive(){return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),@".nuget\packages\microsoft.windows.sdk.buildtools\10.0.26100.4654\microsoft.windows.sdk.buildtools.10.0.26100.4654.nupkg");}
    const string SdkPackageName="microsoft.windows.sdk.buildtools.10.0.26100.4654.nupkg";
    const int SdkFailureCode=12;
    sealed class SdkSetupException:InvalidOperationException{public SdkSetupException(string message,Exception inner):base(message,inner){}}
    static bool IsSdkError(Exception error){while(error!=null){if(error is SdkSetupException)return true;error=error.InnerException;}return false;}
    const string SdkHelpLink="https://www.nuget.org/packages/Microsoft.Windows.SDK.BuildTools/10.0.26100.4654";
    static string SdkHelp(){return "\r\n请从微软官方 NuGet 页面下载指定版本：\r\n"+SdkHelpLink+"\r\n直接下载："+SdkUri+"\r\n中国大陆镜像："+SdkChinaUri+"\r\n将 "+SdkPackageName+" 放到安装程序所在目录，然后重试。";}
    static Dictionary<string,byte[]> VerifiedSdkFiles(string archive,string arch){
        Need(arch=="x64"||arch=="arm64","签名工具架构无效。");
        Plain(archive);using(var f=new FileStream(archive,FileMode.Open,FileAccess.Read,FileShare.Read)){
            Need(f.Length>0&&f.Length<32000000,"签名工具包大小无效。");
            using(var zip=new ZipArchive(f,ZipArchiveMode.Read,true)){
                Need(zip.Entries.Count>0&&zip.Entries.Count<=4096,"签名工具包目录无效。");
                var entries=new Dictionary<string,ZipArchiveEntry>(StringComparer.OrdinalIgnoreCase);
                foreach(var item in zip.Entries){
                    string n=item.FullName;
                    Need(n.Length>0&&n.Length<512&&!n.Contains("\\")&&!n.Contains(":")&&!n.Contains("\0")&&
                        n.TrimEnd('/').Split('/').All(x=>x.Length>0&&x!="."&&x!=".."),"签名工具包路径无效。");
                    string canonical=n.TrimEnd('/');Need(!entries.ContainsKey(canonical),"签名工具包包含重复条目："+n);
                    entries.Add(canonical,item);
                }
                var verified=new Dictionary<string,byte[]>(StringComparer.Ordinal);
                foreach(var n in ToolBinaries.Concat(ToolSidecars)){
                    var key=arch+"/"+n;var expected="bin/10.0.26100.0/"+key;
                    SdkToolPin pin;ZipArchiveEntry entry;
                    Need(SdkToolPins.TryGetValue(key,out pin),"签名工具校验配置缺失："+n);
                    Need(entries.TryGetValue(expected,out entry)&&entry.FullName==expected,"微软签名工具缺少或条目名称不匹配："+n);
                    Need(entry.Length==pin.Size&&pin.Size>0&&pin.Size<32000000,"微软签名工具长度不匹配："+n+"，实际 "+entry.Length+"，预期 "+pin.Size+" 字节。");
                    byte[] bytes=new byte[checked((int)pin.Size)];
                    using(var input=entry.Open()){
                        int pos=0;
                        while(pos<bytes.Length){
                            int count=input.Read(bytes,pos,bytes.Length-pos);
                            Need(count>0,"微软签名工具内容截断："+n);pos+=count;
                        }
                        Need(input.ReadByte()==-1,"微软签名工具实际长度异常："+n);
                    }
                    string actual=Hash(bytes);Need(actual==pin.Sha,"微软签名工具内容校验失败："+n+"\r\n实际 SHA-256："+actual+"\r\n预期 SHA-256："+pin.Sha);
                    verified.Add(n,bytes);
                }
                Need(verified.Count==ToolBinaries.Length+ToolSidecars.Length,"微软签名工具清单不完整。");
                return verified;
            }
        }
    }
    static string KnownSdkArchive(string arch){
        foreach(var path in new[]{Path.Combine(Home,SdkPackageName),LocalSdkArchive()}){
            try{VerifiedSdkFiles(path,arch);return path;}
            catch(IOException){}
            catch(UnauthorizedAccessException){}
            catch(InvalidDataException){}
            catch(InvalidOperationException){}
            catch(ArgumentException){}
            catch(NotSupportedException){}
        }
        return null;
    }
    static bool CachePresent(string arch){return KnownSdkArchive(arch)!=null;}
    static string Inspect(string arch,Package p,bool? cached=null){
        using(var payload=Payload(arch)){
            Need(Hash(payload)==Pinned(arch),"安装数据校验失败。请重新下载完整的 EXE 安装程序。");
            payload.Position=0;
            using(var z=new ZipArchive(payload,ZipArchiveMode.Read,true))ValidateZip(z,arch,null);
        }
        return "CHECK_ONLY_PASS version="+Target+" arch="+arch+" existing="+(p==null?"none":Ver(p).ToString())+
               " sdk="+((cached??CachePresent(arch))?"verified-cache":"official-download-required")+" elevated="+IsAdmin+"; no keys or certificates created.";
    }
    static XDocument ReadXml(Stream s){using(var x=XmlReader.Create(s,new XmlReaderSettings{DtdProcessing=DtdProcessing.Prohibit,XmlResolver=null,MaxCharactersInDocument=1000000}))return XDocument.Load(x);}
    static void CheckManifest(Stream s,string arch){
        var d=ReadXml(s); var ns=d.Root.Name.Namespace;
        var i=d.Root.Element(ns+"Identity");
        Need(i!=null&&(string)i.Attribute("Name")==Identity&&(string)i.Attribute("Publisher")==Publisher&&
          (string)i.Attribute("Version")==Target.ToString()&&(string)i.Attribute("ProcessorArchitecture")==arch,"应用包标识或架构不匹配。");
        Need(d.Descendants().Any(x=>x.Name.LocalName=="Capability"&&(string)x.Attribute("Name")=="runFullTrust")&&
             !d.Descendants().Any(x=>x.Name.LocalName=="Capability"&&Eq((string)x.Attribute("Name"),"uiAccess")),
             "安装包权限清单不符合此版本要求。");
        var dependency=d.Root.Element(ns+"Dependencies");
        Need(dependency!=null&&dependency.Elements(ns+"TargetDeviceFamily").Any(x=>(string)x.Attribute("Name")=="Windows.Desktop"&&
            (string)x.Attribute("MinVersion")=="10.0."+MinimumWindowsBuild+".0"),"安装包最低系统版本与安装程序不一致。");
        var frameworkDependencies=dependency.Elements(ns+"PackageDependency").ToArray();
        Need(!EmbeddedLean?frameworkDependencies.Length==0:
            frameworkDependencies.Length==1&&(string)frameworkDependencies[0].Attribute("Name")==WinRuntimeName&&
            (string)frameworkDependencies[0].Attribute("Publisher")==WinRuntimePublisher&&
            (string)frameworkDependencies[0].Attribute("MinVersion")==WinRuntimeMinimum.ToString(),
            "框架依赖清单不匹配。");
        var a=d.Root.Element(ns+"Applications");
        Need(a!=null&&a.Elements(ns+"Application").Count()==2&&
             a.Elements(ns+"Application").Any(x=>(string)x.Attribute("Id")=="App"&&(string)x.Attribute("Executable")==Roles[0])&&
             a.Elements(ns+"Application").Any(x=>(string)x.Attribute("Id")=="Core"&&(string)x.Attribute("Executable")==Roles[1]&&
                x.Elements().Any(e=>e.Name.LocalName=="VisualElements"&&(string)e.Attribute("AppListEntry")=="none")),
             "安装包没有正确的主程序及独立 Core。");
    }
    static void ValidateZip(ZipArchive z,string arch,string destination){
        var names=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        Need(z.Entries.Count>0&&z.Entries.Count<15000,"安装包文件数量异常。");
        long size=0;
        foreach(var e in z.Entries){
            string n=e.FullName;
            Need(n.Length<235&&!n.Contains("\\")&&!n.Contains(":")&&n.Split('/').All(x=>x.Length>0&&x!="."&&x!=".."&&!x.EndsWith(".")&&!x.EndsWith(" ")&&x.IndexOfAny(Path.GetInvalidFileNameChars())<0)
                 &&names.Add(n),"安装包包含不安全的文件路径："+n);
            Need((e.ExternalAttributes&0xf0000000)!=unchecked((int)0xa0000000)&&(e.ExternalAttributes&0x400)==0,"安装包包含链接："+n);
            checked{size+=e.Length;} Need(size<1500000000,"安装包解压体积异常。");
            Need(!Eq(n,"AppxSignature.p7x")&&!Eq(n,"AppxBlockMap.xml")&&!Eq(n,"[Content_Types].xml")&&!Eq(n,"local-signer.sha256")&&!n.EndsWith(".pfx",StringComparison.OrdinalIgnoreCase)&&!n.EndsWith(".cer",StringComparison.OrdinalIgnoreCase),"应用数据包含意外的签名或证书。");
            if(destination!=null){
                string outPath=Path.Combine(destination,n.Replace('/','\\'));
                Directory.CreateDirectory(Path.GetDirectoryName(outPath));
                e.ExtractToFile(outPath,false);
            }
        }
        var manifest=z.GetEntry("AppxManifest.xml"); Need(manifest!=null,"应用清单不存在。");
        using(var s=manifest.Open())CheckManifest(s,arch);
        foreach(var role in Roles){var e=z.GetEntry(role); Need(e!=null,"缺少程序文件："+role);
            using(var s=e.Open())using(var br=new BinaryReader(s)){
                var header=br.ReadBytes(64); Need(header.Length==64&&BitConverter.ToUInt16(header,0)==0x5a4d,"文件头不正确："+role);
                int offset=BitConverter.ToInt32(header,60);Need(offset>=64&&offset<=65536,"PE 标头偏移异常："+role);
                Need(br.ReadBytes(offset-64).Length==offset-64&&br.ReadUInt32()==0x4550&&br.ReadUInt16()==(arch=="arm64"?0xaa64:0x8664),"程序架构错误："+role);
            }
        }
    }
    static string SecureDir(string parent,string label){
        var admin=new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid,null);
        var system=new SecurityIdentifier(WellKnownSidType.LocalSystemSid,null);
        var account=new SecurityIdentifier(Sid);
        var acl=new DirectorySecurity();acl.SetAccessRuleProtection(true,false);acl.SetOwner(admin);
        foreach(var allowed in new[]{admin,system}){
            acl.AddAccessRule(new FileSystemAccessRule(allowed,FileSystemRights.FullControl,InheritanceFlags.ContainerInherit|InheritanceFlags.ObjectInherit,PropagationFlags.None,AccessControlType.Allow));
        }
        acl.AddAccessRule(new FileSystemAccessRule(account,FileSystemRights.ReadAndExecute,InheritanceFlags.ContainerInherit|InheritanceFlags.ObjectInherit,PropagationFlags.None,AccessControlType.Allow));
        string output=Path.Combine(parent,label+Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(output,acl);
        Need((File.GetAttributes(output)&FileAttributes.ReparsePoint)==0,"安全工作目录是链接。");
        return output;
    }
    const long SdkOriginalLength=22466142;
    static string SdkArchiveDiagnostic(string archive){
        try{
            Plain(archive);long length=new FileInfo(archive).Length;
            return "\r\n工具包实际大小："+length+" 字节；原始官方包 "+SdkOriginalLength+" 字节。"+
                (length>0&&length<32000000?"\r\n实际 SHA-256："+Hash(archive):"")+
                "\r\n原始官方包 SHA-256："+SdkSha;
        }catch{return "";}
    }
    static bool AllowedSdkUrl(Uri uri){
        if(uri==null||!uri.IsAbsoluteUri||uri.Scheme!=Uri.UriSchemeHttps||!uri.IsDefaultPort||
            !String.IsNullOrEmpty(uri.UserInfo)||!String.IsNullOrEmpty(uri.Query)||!String.IsNullOrEmpty(uri.Fragment))return false;
        // Only the exact pinned package path on the official endpoint or the observed
        // Microsoft Azure China NuGet routing endpoints may be followed.
        var host=uri.IdnHost.ToLowerInvariant();
        return (host=="api.nuget.org"||host=="nuget.azure.cn")&&
            uri.AbsolutePath==new Uri(SdkUri).AbsolutePath;
    }
    static void DownloadSdk(string archive){DownloadSdkFrom(archive,SdkUri);}
    static void DownloadSdkFrom(string archive,string source){
        ServicePointManager.SecurityProtocol=SecurityProtocolType.Tls12;
        var elapsed=Stopwatch.StartNew();Uri uri=new Uri(source);
        var visited=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        for(int hop=0;hop<=3;hop++){
            Need(AllowedSdkUrl(uri)&&visited.Add(uri.AbsoluteUri),"微软工具下载重定向无效。");
            var request=(HttpWebRequest)WebRequest.Create(uri);
            request.AllowAutoRedirect=false;request.Timeout=25000;request.ReadWriteTimeout=25000;
            using(var reply=(HttpWebResponse)request.GetResponse()){
                int code=(int)reply.StatusCode;
                if(code==301||code==302||code==303||code==307||code==308){
                    Uri next=null;Need(hop<3&&Uri.TryCreate(uri,reply.Headers[HttpResponseHeader.Location],out next)&&AllowedSdkUrl(next),
                        "签名工具下载遇到非受信任的重定向位置。");
                    uri=next;continue;
                }
                Need(code==200,"微软工具服务器返回 HTTP "+code+"。");
                Need(reply.ContentType==null||!reply.ContentType.StartsWith("text/",StringComparison.OrdinalIgnoreCase),"微软工具服务器返回了文本而不是软件包：HTTP "+code+"，MIME "+reply.ContentType+"。");
                long expected=reply.ContentLength;Need(expected<0||(expected>0&&expected<32000000),"微软工具下载响应长度异常。");
                using(var input=reply.GetResponseStream())using(var output=new FileStream(archive,FileMode.CreateNew)){
                    var buffer=new byte[65536]; int n; long bytes=0;
                    while((n=input.Read(buffer,0,buffer.Length))>0){
                        bytes+=n;Need(bytes<32000000,"微软工具下载体积异常。");
                        Need(elapsed.Elapsed<TimeSpan.FromSeconds(180),"微软工具下载超时。");
                        output.Write(buffer,0,n);
                    }
                    Need(expected<0||bytes==expected,"微软工具下载不完整：收到 "+bytes+"，响应声明 "+expected+" 字节。");
                }
                return;
            }
        }
        throw new InvalidOperationException("微软工具下载重定向次数过多。");
    }
    static Dictionary<string,byte[]> AcquireSdkFiles(string secure,string arch,bool useCache){
        if(useCache){
            var local=Path.Combine(secure,"sdk-local.nupkg");
            try{
                string source=KnownSdkArchive(arch);Need(source!=null,"本地签名工具包已变更或不可用。");
                File.Copy(source,local,false);return VerifiedSdkFiles(local,arch);
            }catch(Exception e){throw new InvalidOperationException(e.Message+SdkArchiveDiagnostic(local),e);}
        }
        // A downloaded archive is never trusted until all 14 pinned files for the target
        // architecture have the exact expected names, lengths and content hashes.
        Exception failure=null;string diagnostic="";
        for(int attempt=1;attempt<=2;attempt++){
            string archive=Path.Combine(secure,"sdk-attempt-"+attempt+".nupkg");
            try{
                DownloadSdkFrom(archive,attempt==1?SdkUri:SdkChinaUri);return VerifiedSdkFiles(archive,arch);
            }catch(Exception e)when(e is WebException||e is IOException||e is InvalidDataException||e is InvalidOperationException||e is UnauthorizedAccessException){
                failure=e;diagnostic=SdkArchiveDiagnostic(archive);
            }
        }
        throw new InvalidOperationException("已尝试 NuGet.org 和 Azure 中国镜像，均未取得完整且匹配的签名工具。"+failure.Message+diagnostic,failure);
    }
    static void ResolveSdk(string secure,string folder,string arch,bool useCache){
        try{
            // Byte identity of each selected tool is enforced even if different repository
            // signatures or packaging metadata modify the original ZIP envelope. Nothing else
            // is extracted or executed.
            var files=AcquireSdkFiles(secure,arch,useCache);
            Directory.CreateDirectory(folder);
            foreach(var n in ToolBinaries.Concat(ToolSidecars)){
                string path=Path.Combine(folder,n);
                using(var output=new FileStream(path,FileMode.CreateNew,FileAccess.Write,FileShare.None))
                    output.Write(files[n],0,files[n].Length);
                Need(Hash(path)==SdkToolPins[arch+"/"+n].Sha,"微软签名工具写入后校验失败："+n);
                if(ToolBinaries.Contains(n)){
                    VerifyWindowsTrust(path);
                    using(var sc=new X509Certificate2(X509Certificate.CreateFromSignedFile(path))){
                        Need(sc.Subject.Split(',').Any(x=>x.Trim()=="O=Microsoft Corporation"),"微软签名发布者不匹配："+n);
                    }
                }
            }
        }catch(Exception e){throw new SdkSetupException("无法验证或取得微软签名工具。"+e.Message+SdkHelp(),e);}
    }
    static string Q(string token){
        Need(!token.Contains("\"")&&!token.EndsWith("\\"),"工具参数格式无效。");
        return "\""+token+"\"";
    }
    static void RunTool(string folder,string name,params string[] args){
        var info=new ProcessStartInfo(Path.Combine(folder,name),String.Join(" ",args.Select(Q))){
            UseShellExecute=false,WorkingDirectory=folder,RedirectStandardOutput=true,RedirectStandardError=true,CreateNoWindow=true
        };
        info.EnvironmentVariables["PATH"]=Environment.SystemDirectory;
        info.EnvironmentVariables["TEMP"]=Path.GetDirectoryName(folder);info.EnvironmentVariables["TMP"]=info.EnvironmentVariables["TEMP"];
        using(var p=Process.Start(info)){
            var output=p.StandardOutput.ReadToEndAsync();var error=p.StandardError.ReadToEndAsync();
            if(!p.WaitForExit(180000)){p.Kill();p.WaitForExit();throw new TimeoutException(name+" 运行超时。");}
            Task.WaitAll(output,error);
            Need(p.ExitCode==0,name+" 退出码 "+p.ExitCode+": "+output.Result+" "+error.Result);
        }
    }
    [StructLayout(LayoutKind.Sequential)] struct TrustFile{public uint Cb;public IntPtr File,Handle,Subject;}
    [StructLayout(LayoutKind.Sequential)] struct TrustData{
        public uint Cb;public IntPtr Policy,Sip;public uint Ui,Revoke,Union;public IntPtr Info;
        public uint Action;public IntPtr State,Url;public uint Flags,Context;public IntPtr Settings;
    }
    [DllImport("wintrust.dll",ExactSpelling=true,PreserveSig=true)] static extern int WinVerifyTrust(IntPtr win,ref Guid id,ref TrustData data);
    static void VerifyWindowsTrust(string path){
        var action=new Guid("00AAC56B-CD44-11D0-8CC2-00C04FC295EE");
        IntPtr str=Marshal.StringToCoTaskMemUni(path);
        IntPtr ptr=Marshal.AllocCoTaskMem(Marshal.SizeOf(typeof(TrustFile)));
        var file=new TrustFile{Cb=(uint)Marshal.SizeOf(typeof(TrustFile)),File=str};
        var data=new TrustData{Cb=(uint)Marshal.SizeOf(typeof(TrustData)),Ui=2,Union=1,Info=ptr,Action=1};
        try{
            Marshal.StructureToPtr(file,ptr,false);
            int r=WinVerifyTrust(new IntPtr(-1),ref action,ref data);
            Need(r==0,"Windows 签名验证失败："+Path.GetFileName(path)+" (0x"+r.ToString("X8")+")");
        }finally{
            data.Action=2;WinVerifyTrust(new IntPtr(-1),ref action,ref data);
            Marshal.FreeCoTaskMem(ptr);Marshal.FreeCoTaskMem(str);
        }
    }
    static void VerifySigner(string path,string pin){
        VerifyWindowsTrust(path);
        using(var sc=new X509Certificate2(X509Certificate.CreateFromSignedFile(path))){
            Need(Hash(sc.RawData)==pin&&sc.Subject==Publisher,"已签文件发布者或证书不匹配："+Path.GetFileName(path));
        }
    }
}
