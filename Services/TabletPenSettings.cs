using System.Threading.Tasks;

namespace TouchAssistant.Services;

internal static class TabletPenSettings
{
    internal static Task Open()
    {
        SystemControl.Launch("ms-settings:pen");
        return Task.CompletedTask;
    }
}
