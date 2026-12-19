using System;
namespace TouchAssistant.Core;
internal static class InputSurfacePolicy
{
    // Geometry cannot identify this host: virtualized coordinates can make it look small.
    public static bool IsSharedRoot(long parent,string className)
        =>parent==0&&className.Equals("Windows.UI.Core.CoreWindow",StringComparison.OrdinalIgnoreCase);
}
