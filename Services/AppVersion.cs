using System;
namespace TouchAssistant.Services;
internal static class AppVersion
{
    internal static string Display
    {
        get {
            string current=Current;
            return Version.TryParse(current,out var version)&&version.Revision==0?version.ToString(3):current;
        }
    }

    internal static string Current
    {
        get {
            try { var v=Windows.ApplicationModel.Package.Current.Id.Version;return $"{v.Major}.{v.Minor}.{v.Build}.{v.Revision}"; }
            catch { return typeof(AppVersion).Assembly.GetName().Version?.ToString()??"0.0.0.0"; }
        }
    }
}
