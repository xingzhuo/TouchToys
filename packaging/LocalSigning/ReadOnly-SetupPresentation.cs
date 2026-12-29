using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Windows.Forms;

static class SetupPresentationProbe{
    const BindingFlags Static=BindingFlags.NonPublic|BindingFlags.Static;
    const BindingFlags Instance=BindingFlags.NonPublic|BindingFlags.Public|BindingFlags.Instance;
    static void Need(bool ok,string text){if(!ok)throw new InvalidOperationException(text);}
    static IEnumerable<Control> All(Control c){
        foreach(Control child in c.Controls){yield return child;foreach(var sub in All(child))yield return sub;}
    }
    static object Call(object target,string member,params object[] args){return target.GetType().GetMethod(member,Instance).Invoke(target,args);}
    static Form NewForm(Type t){return (Form)Activator.CreateInstance(t,Instance,null,new object[]{false},null);}
    static T Find<T>(Form form,string name) where T:Control{return All(form).OfType<T>().Single(x=>x.Name==name);}
    static object Phase(Type e,string name){return Enum.Parse(e,name);}
    [STAThread] static int Main(string[] args){
        if(args.Length!=2)return 2;
        try{
            var asm=Assembly.LoadFrom(Path.GetFullPath(args[0]));
            var installer=asm.GetType("Installer",true);
            var formType=installer.GetNestedType("SetupWindow",BindingFlags.NonPublic);
            var planType=installer.GetNestedType("InstallationPlan",BindingFlags.NonPublic);
            var phaseType=installer.GetNestedType("InstallPhase",BindingFlags.NonPublic);
            var arch=(string)installer.GetField("EmbeddedArch",Static).GetValue(null);
            Need(arch==args[1],"Wrong embedded architecture");
            var plan=Activator.CreateInstance(planType,Instance,null,new object[]{true},null);
            var fresh=Activator.CreateInstance(planType,Instance,null,new object[]{false},null);
            Need((int)Call(plan,"get_Total")==9&&(int)Call(fresh,"get_Total")==8,"Incorrect real phase count");
            try{Call(fresh,"At",Phase(phaseType,"Backup"),null);throw new Exception("Unexpected fresh install backup stage.");}
            catch(TargetInvocationException e){Need(e.InnerException is InvalidOperationException,"Unexpected omitted phase response");}
            using(var form=NewForm(formType)){
                Need(!form.Visible,"Probe must never show setup");
                var buttons=All(form).OfType<Button>().OrderBy(x=>x.Text).ToArray();
                Need(buttons.Length==2&&buttons.Any(x=>x.Text=="安装")&&buttons.Any(x=>x.Text=="取消"),"Unexpected visible setup controls");
                var version=Find<Label>(form,"Version");var systems=Find<Label>(form,"SupportedSystems");
                var status=Find<Label>(form,"Status");var progress=Find<ProgressBar>(form,"InstallProgress");
                var go=Find<Button>(form,"Install");var cancel=Find<Button>(form,"Cancel");
                var details=Find<RichTextBox>(form,"Details");
                Need(version.Text.Contains(installer.GetField("Target",Static).GetValue(null).ToString())&&version.Text.Contains(arch.ToUpperInvariant()),"Missing version/arch");
                Need(systems.Text.Contains("Windows 10 2004")&&systems.Text.Contains("19041")&&systems.Text.Contains("Windows 11")&&systems.Text.Contains("19044")&&systems.Text.Contains("尚未经实机验收"),"Missing or misleading OS support");
                var labels=String.Join("\n",All(form).OfType<Label>().Select(x=>x.Text));
                Need(!labels.Contains("检查安装包")&&!labels.Contains("解压")&&!labels.Contains("脚本")&&!labels.Contains("Core")&&!labels.Contains("兼容"),"Unwanted explanatory text");
                Need(progress.Value==0&&status.Text=="等待安装"&&(int)formType.GetField("ExitCode",Instance).GetValue(form)==1223,"Invalid initial/cancel state");
                Call(form,"SetBusy",true);
                Need(!go.Enabled&&!cancel.Enabled,"Installed sequence must not be interruptible after setup starts");
                Call(form,"ApplyProgress",Call(plan,"At",Phase(phaseType,"Extract"),null));
                Need(progress.Style==ProgressBarStyle.Marquee&&status.Text.Contains("阶段 1 / 9")&&!status.Text.Contains("%"),"Fake or missing extraction progress");
                Call(form,"ApplyProgress",Call(plan,"At",Phase(phaseType,"Deploy"),(int?)42));
                Need(progress.Style==ProgressBarStyle.Continuous&&progress.Value==42&&status.Text.Contains("Windows 部署 42%"),"Deployment percentage not bound to actual reported value");
                Call(form,"ApplyProgress",Call(plan,"At",Phase(phaseType,"Tools"),null));
                Need(progress.Value==42&&status.Text.Contains("42%"),"Delayed prior stage overrode progress");
                Call(form,"ApplyProgress",Call(plan,"At",Phase(phaseType,"Cleanup"),null));
                Need(progress.Style==ProgressBarStyle.Marquee&&status.Text.Contains("阶段 9 / 9"),"Cleanup not represented");
                Call(form,"ShowSuccess","TEST_SUCCESS_RESULT");
                Call(form,"SetBusy",false);
                Need(progress.Value==100&&go.Text=="完成"&&status.Text=="安装完成"&&details.Text=="TEST_SUCCESS_RESULT"&&
                    (int)formType.GetField("ExitCode",Instance).GetValue(form)==0,"Missing inline result");
                Call(form,"ApplyProgress",Call(plan,"At",Phase(phaseType,"Deploy"),(int?)40));
                Need(progress.Value==100&&status.Text=="安装完成","Delayed progress overwrote result");
                Need(!form.Visible,"Probe showed form unexpectedly");
            }
            using(var form=NewForm(formType)){
                Call(form,"ShowError",new InvalidOperationException("TEST_ERROR_DETAIL"));
                Need(Find<Label>(form,"Status").Text=="安装未完成"&&Find<RichTextBox>(form,"Details").Text=="TEST_ERROR_DETAIL"&&
                    Find<ProgressBar>(form,"InstallProgress").Value==0&&(int)formType.GetField("ExitCode",Instance).GetValue(form)==1,"Inline error missing");
                Call(form,"ShowCancelled","TEST_CANCEL");
                Need(Find<Label>(form,"Status").Text=="TEST_CANCEL"&&
                    (int)formType.GetField("ExitCode",Instance).GetValue(form)==1223,"Cancel exit/result lost");
            }
            string cached=(string)installer.GetMethod("ConsentText",Static).Invoke(null,new object[]{true,false});
            string fromWeb=(string)installer.GetMethod("ConsentText",Static).Invoke(null,new object[]{false,true});
            foreach(string required in new[]{"受信任的根证书颁发机构","受信任人存储","临时私钥","是否同意并继续安装","选“否”不会"})
                Need(cached.Contains(required)&&fromWeb.Contains(required),"Missing required consent: "+required);
            Need(!cached.Contains("api.nuget.org")&&fromWeb.Contains("api.nuget.org")&&fromWeb.Contains("固定校验值及签名")&&
                 fromWeb.Contains("将尝试关闭旧版")&&!cached.Contains("将尝试关闭旧版"),"Wrong combined consent");
            Need(!fromWeb.Contains("Core")&&!fromWeb.Contains("UIAccess")&&!fromWeb.Contains("兼容"),"Unwanted technical introduction in consent");
            Console.WriteLine("SETUP_PRESENTATION_PASS "+arch+"; 2 buttons; OS/version; 8/9 phases; real deployment percentage; inline success/error/cancel; one contextual consent; hidden no installation.");
            return 0;
        }catch(Exception e){Console.Error.WriteLine(e);return 1;}
    }
}
