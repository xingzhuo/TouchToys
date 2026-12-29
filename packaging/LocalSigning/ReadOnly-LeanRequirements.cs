using System;using System.IO;using System.Reflection;
class LeanProbe{
const BindingFlags F=BindingFlags.NonPublic|BindingFlags.Static;
static void Need(bool b,string s){if(!b)throw new Exception(s);}
static object Call(Type t,string n,params object[] a){return t.GetMethod(n,F).Invoke(null,a);}
static int Main(string[] args){
try{var a=Assembly.LoadFrom(args[0]);var t=a.GetType("Installer",true);
foreach(var arch in new[]{"x64","arm64"}){
Need(Call(t,"FormatMissingRequirements",arch,true,true)==null,"satisfied");
var one=(string)Call(t,"FormatMissingRequirements",arch,false,true);Need(one.Contains("windows-"+arch+"-installer")&&!one.Contains("windowsappruntimeinstall"),"desktop link");
var two=(string)Call(t,"FormatMissingRequirements",arch,true,false);Need(two.Contains("windowsappruntimeinstall-"+arch+".exe")&&!two.Contains("runtime-desktop-"),"runtime link");
var all=(string)Call(t,"FormatMissingRequirements",arch,false,false);Need(all.Contains("windows-"+arch+"-installer")&&all.Contains("windowsappruntimeinstall-"+arch+".exe"),"both links");}
string root=args[1];Directory.CreateDirectory(root);
Need(!(bool)Call(t,"VersionPresent",root,"fake","coreclr.dll","x64",true,false),"missing runtime");
string bad=Path.Combine(root,@"fake\8.0.22");Directory.CreateDirectory(bad);File.Copy(args[0],Path.Combine(bad,"coreclr.dll"));Need(!(bool)Call(t,"VersionPresent",root,"fake","coreclr.dll","x64",true,false),"old runtime");
string good=Path.Combine(root,@"fake\8.0.23");Directory.CreateDirectory(good);File.Copy(args[0],Path.Combine(good,"coreclr.dll"));Need((bool)Call(t,"VersionPresent",root,"fake","coreclr.dll","x64",true,false),"required version");Need(!(bool)Call(t,"VersionPresent",root,"fake","coreclr.dll","arm64",true,false),"wrong machine");
Need(Call(t,"MissingRequirements","x64")==null,"current preflight");Console.WriteLine("LEAN_DEPENDENCY_FIXTURES_PASS: missing/old/matching/wrong machine, both architecture official links, actual host ready");return 0;}catch(Exception e){Console.Error.WriteLine(e);return 1;}
}}