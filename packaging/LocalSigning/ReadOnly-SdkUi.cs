using System;using System.IO;using System.Reflection;using System.Windows.Forms;
static class SdkUiProbe{
const BindingFlags S=BindingFlags.NonPublic|BindingFlags.Static;
const BindingFlags I=BindingFlags.Public|BindingFlags.NonPublic|BindingFlags.Instance;
static void Need(bool b,string s){if(!b)throw new Exception(s);}
[STAThread]static int Main(string[] args){
try{
var t=Assembly.LoadFrom(args[0]).GetType("Installer",true);
string help=(string)t.GetMethod("SdkHelp",S).Invoke(null,null);
var e=(Exception)Activator.CreateInstance(t.GetNestedType("SdkSetupException",BindingFlags.NonPublic),I,null,new object[]{help,new IOException("synthetic SDK download failure")},null);
using(var form=(Form)Activator.CreateInstance(t.GetNestedType("SetupWindow",BindingFlags.NonPublic),I,null,new object[]{false},null)){
Need(!form.Visible,"unexpected visible UI");
var type=form.GetType();type.GetMethod("ShowError",I).Invoke(form,new object[]{new InvalidOperationException(help,e)});
var details=(RichTextBox)type.GetField("details",I).GetValue(form);
var go=(Button)type.GetField("go",I).GetValue(form);
Need(details.DetectUrls&&details.Text.Contains("https://www.nuget.org/packages/Microsoft.Windows.SDK.BuildTools/10.0.26100.4654")&&details.Text.Contains("https://api.nuget.org/v3-flatcontainer/")&&details.Text.Contains("https://nuget.azure.cn/v3-flatcontainer/")&&details.Text.Contains("microsoft.windows.sdk.buildtools.10.0.26100.4654.nupkg")&&details.Text.Contains("所在目录"),"manual retry links or filename missing");
Need(go.Text=="重试"&&(int)type.GetField("ExitCode",I).GetValue(form)==12,"SDK retry state missing");
Need(!form.Visible,"UI unexpectedly shown");
}
Console.WriteLine("SDK_MANUAL_RETRY_UI_PASS "+args[1]+"; exact links, filename, Retry and typed parent failure code; hidden window only");return 0;
}catch(Exception e){Console.Error.WriteLine(e);return 1;}
}}