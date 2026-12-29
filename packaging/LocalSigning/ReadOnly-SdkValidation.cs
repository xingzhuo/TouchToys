using System;using System.IO;using System.Reflection;using System.Collections;
static class SdkValidationProbe{
const BindingFlags F=BindingFlags.Static|BindingFlags.NonPublic;
static void Need(bool b,string s){if(!b)throw new Exception(s);}
static object Call(Type t,string n,params object[] a){return t.GetMethod(n,F).Invoke(null,a);}
static void Accept(Type t,string p,string arch){var r=(IDictionary)Call(t,"VerifiedSdkFiles",p,arch);Need(r.Count==14,"wrong count "+arch);}
static void Refuse(Type t,string p,string arch){try{Call(t,"VerifiedSdkFiles",p,arch);throw new Exception("Accepted malformed archive: "+Path.GetFileName(p));}catch(TargetInvocationException e){Console.WriteLine("REJECT "+arch+" "+Path.GetFileName(p)+" "+e.InnerException.GetType().Name);}}
static int Main(string[] args){
try{
var t=Assembly.LoadFrom(args[0]).GetType("Installer",true);
foreach(string arch in new[]{"x64","arm64"}){
Accept(t,args[1],arch);Accept(t,Path.Combine(args[2],"repacked.nupkg"),arch);
Need((bool)Call(t,"CachePresent",arch),"trusted cache rejected");
foreach(string n in new[]{"modified","manifest-modified","short","missing","duplicate","case-duplicate","slash-duplicate"})Refuse(t,Path.Combine(args[2],arch+"-"+n+".nupkg"),arch);
Refuse(t,Path.Combine(args[2],"html.nupkg"),arch);Refuse(t,Path.Combine(args[2],"truncated.nupkg"),arch);
if(args.Length>3)Accept(t,args[3],arch);
Console.WriteLine("SDK_PINNED_ENTRIES_PASS "+arch+" (14 pins, exact old archive and changed envelope accepted, 9 corrupt variants rejected)");
}
var help=(string)Call(t,"SdkHelp");
var official=new Uri("https://api.nuget.org/v3-flatcontainer/microsoft.windows.sdk.buildtools/10.0.26100.4654/microsoft.windows.sdk.buildtools.10.0.26100.4654.nupkg");
foreach(string host in new[]{"api.nuget.org","nuget.azure.cn"})Need((bool)Call(t,"AllowedSdkUrl",new Uri("https://"+host+official.AbsolutePath)),"blocked exact known HTTPS path");
foreach(string url in new[]{"http://api.nuget.org"+official.AbsolutePath,"https://example.org"+official.AbsolutePath,"https://nuget.cdn.azure.cn"+official.AbsolutePath,"https://api.nuget.org:444"+official.AbsolutePath,"https://api.nuget.org/wrong.nupkg",official.AbsoluteUri+"?redirect=evil","https://user@api.nuget.org"+official.AbsolutePath})Need(!(bool)Call(t,"AllowedSdkUrl",new Uri(url)),"unsafe redirect accepted "+url);
Console.WriteLine("SDK_HTTPS_REDIRECT_ALLOWLIST_PASS");
string adjacent=Path.Combine(AppDomain.CurrentDomain.BaseDirectory,"microsoft.windows.sdk.buildtools.10.0.26100.4654.nupkg");
Need(!File.Exists(adjacent),"manual fixture output already exists");
try{
    File.Copy(Path.Combine(args[2],"html.nupkg"),adjacent);
    Need(!String.Equals((string)Call(t,"KnownSdkArchive","x64"),adjacent,StringComparison.OrdinalIgnoreCase),"bad adjacent package selected");
    File.Copy(Path.Combine(args[2],"repacked.nupkg"),adjacent,true);
    foreach(string arch in new[]{"x64","arm64"}){
        Need(String.Equals((string)Call(t,"KnownSdkArchive",arch),adjacent,StringComparison.OrdinalIgnoreCase),"retry did not recheck adjacent package");
        string folder=Path.Combine(args[2],"manual-acquire-"+arch+"-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(folder);
        var files=(IDictionary)Call(t,"AcquireSdkFiles",folder,arch,true);
        Need(files.Count==14,"manual package was not checked");
        Need((string)t.GetMethod("Hash",F,null,new[]{typeof(string)},null).Invoke(null,new object[]{Path.Combine(folder,"sdk-local.nupkg")})==(string)t.GetMethod("Hash",F,null,new[]{typeof(string)},null).Invoke(null,new object[]{adjacent}),"manual source not copied");
    }
    Console.WriteLine("SDK_MANUAL_RETRY_PASS: bad adjacent ignored, corrected adjacent subsequently selected and validated in secure acquisition for both arches");
}finally{File.Delete(adjacent);}Need(help.Contains("https://www.nuget.org/packages/Microsoft.Windows.SDK.BuildTools/10.0.26100.4654")&&help.Contains("https://api.nuget.org/v3-flatcontainer/")&&help.Contains("https://nuget.azure.cn/v3-flatcontainer/")&&help.Contains("所在目录"),"manual guidance missing");
return 0;}catch(Exception e){Console.Error.WriteLine(e);return 1;}
}}