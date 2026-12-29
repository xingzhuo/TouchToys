using System;using System.IO;using System.Reflection;using System.Collections;
static class ReadOnlySdkDownload{
const BindingFlags F=BindingFlags.Static|BindingFlags.NonPublic;
static int Main(string[] args){
if(args.Length!=4)return 2;
try{var t=Assembly.LoadFrom(args[0]).GetType("Installer",true);
t.GetMethod("DownloadSdkFrom",F).Invoke(null,new object[]{args[1],args[3]});
var files=(IDictionary)t.GetMethod("VerifiedSdkFiles",F).Invoke(null,new object[]{args[1],args[2]});
if(files.Count!=14)throw new Exception("SDK wrong count");
Console.WriteLine("SDK_READONLY_DOWNLOAD_PASS "+args[2]+" "+new FileInfo(args[1]).Length+" bytes, all 14 pins");
return 0;}catch(Exception e){Console.Error.WriteLine(e);return 1;}
}}