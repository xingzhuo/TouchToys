using System;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Xml.Linq;

static class SingleExeInspect {
    const BindingFlags Flags=BindingFlags.Static|BindingFlags.NonPublic;
    static void Need(bool ok,string message){if(!ok)throw new InvalidOperationException(message);}
    static bool Rejected(MethodInfo method,params object[] args){
        try{method.Invoke(null,args);return false;}
        catch(TargetInvocationException e){if(e.InnerException is InvalidOperationException)return true;throw;}
    }
    static int Main(string[] args){
        if(args.Length!=2)return 2;
        try{
            var a=Assembly.LoadFrom(Path.GetFullPath(args[0]));
            var t=a.GetType("Installer",true);
            var arch=args[1]; Need((string)t.GetField("EmbeddedArch",Flags).GetValue(null)==arch,"Unexpected probe assembly architecture");
            Need(Rejected(t.GetMethod("CheckArchitecture",Flags),arch=="x64"?"arm64":"x64"),"Wrong machine admission");
            t.GetMethod("CheckArchitecture",Flags).Invoke(null,new object[]{arch});
            Console.WriteLine("WRONG_ARCH_GUARD_PASS");
            var old=t.GetMethod("Current",Flags).Invoke(null,new object[]{Activator.CreateInstance(
                Type.GetType("Windows.Management.Deployment.PackageManager, Windows, ContentType=WindowsRuntime",true))});
            string existing=old==null?"none":t.GetMethod("Ver",Flags).Invoke(null,new object[]{old}).ToString();
            var target=(Version)t.GetField("Target",Flags).GetValue(null);
            bool expected=old!=null&&Version.Parse(existing)>=target;
            Need(Rejected(t.GetMethod("StopIfUnsafe",Flags),old)==expected,"Unexpected existing-version guard");
            Console.WriteLine(expected?"SAME_OR_NEWER_VERSION_REFUSES_AS_DESIGNED":"EXISTING_VERSION_GUARD_ALLOWS_NEWER");
            using(var payload=a.GetManifestResourceStream("TouchToys.Payload.zip"))
            using(var z=new ZipArchive(payload,ZipArchiveMode.Read)){
                XDocument doc;
                using(var s=z.GetEntry("AppxManifest.xml").Open())doc=XDocument.Load(s);
                var capabilities=doc.Root.Element(doc.Root.Name.Namespace+"Capabilities");
                Need(capabilities!=null,"Missing capabilities");
                capabilities.Add(new XElement(XName.Get("Capability","http://schemas.microsoft.com/appx/manifest/foundation/windows10/restrictedcapabilities"),new XAttribute("Name","uiAccess")));
                using(var altered=new MemoryStream()){
                    doc.Save(altered);altered.Position=0;
                    Need(Rejected(t.GetMethod("CheckManifest",Flags),altered,arch),"Restricted capability accepted");
                }
            }
            Console.WriteLine("UNSUPPORTED_CAPABILITY_REJECT_PASS"); string report=(string)t.GetMethod("Inspect",Flags).Invoke(null,new object[]{arch,null,null}); Need(report.StartsWith("CHECK_ONLY_PASS version=")&&report.Contains("arch="+arch),"Internal payload inspection failed");Console.WriteLine(arch.ToUpperInvariant()+"_PAYLOAD_INSPECT_PASS");
            return 0;
        }catch(Exception e){Console.Error.WriteLine(e);return 1;}
    }
}
