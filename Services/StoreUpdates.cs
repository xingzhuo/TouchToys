using System;
using System.Threading.Tasks;
using Microsoft.UI.Xaml;
using Windows.Services.Store;
namespace TouchAssistant.Services;
internal static class StoreUpdates
{
    internal static bool Available {get {try{return Windows.ApplicationModel.Package.Current.SignatureKind==Windows.ApplicationModel.PackageSignatureKind.Store;}catch{return false;}}}
    internal static async Task<string> CheckAsync(Window owner)
    {
        using var activity=UI.Ui.EnterHostWork();if(activity==null)return "";
        try{
            // StoreContext is retained only for user-initiated app-update checks; no purchase or license flow uses it.
            var context=StoreContext.GetDefault();WinRT.Interop.InitializeWithWindow.Initialize(context,UI.Ui.Handle(owner));
            var updates=await context.GetAppAndOptionalStorePackageUpdatesAsync();
            if(UI.Ui.HostExitStarted)return "";
            if(updates.Count==0)return "已是最新版本";
            // The Store asks the user before downloading/installing an update.
            var result=await context.RequestDownloadAndInstallStorePackageUpdatesAsync(updates);
            if(UI.Ui.HostExitStarted)return "";
            return result.OverallState==StorePackageUpdateState.Completed?"更新已安装":"更新尚未完成，可稍后重试";
        }catch(Exception error){Diagnostics.Error(error,"Store.Update");return "无法检查更新，请稍后重试";}
    }
}
