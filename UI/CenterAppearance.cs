using TouchAssistant.Models;
namespace TouchAssistant.UI;

// Value snapshot: ordinary feature settings must not rebuild the panel theme or backdrop.
internal readonly record struct CenterAppearance(
    PanelMaterial Material,PanelMaterial? Atrium,int ColorMode,bool SystemAccent,string Accent,
    string Solid,double Radius,
    (double BlurLod,double BlurMix,double RefractionDip,double Dispersion,double Transparency,string Tint,double Highlight,double Shadow) Glass)
{
    internal static CenterAppearance Read(Settings s)
    {
        var g=s.CustomGlass;
        return new(s.MaterialFor("ControlCenter"),s.AtriumFor("ControlCenter"),s.ColorModeFor("ControlCenter"),
            s.UseSystemAccent,s.AccentColor,s.PanelSolidColor,s.ControlCenterCornerRadius,
            (g.BlurLod,g.BlurMix,g.RefractionDip,g.Dispersion,g.Transparency,g.Tint,g.Highlight,g.Shadow));
    }
}
