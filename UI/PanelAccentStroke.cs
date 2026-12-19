using Microsoft.UI.Xaml.Media;

namespace TouchAssistant.UI;

internal static class PanelAccentStroke
{
    internal static SolidColorBrush Brush(bool dark)
    {
        return new SolidColorBrush(dark ? Windows.UI.Color.FromArgb(70,255,255,255) : Windows.UI.Color.FromArgb(55,0,0,0));
    }
}
