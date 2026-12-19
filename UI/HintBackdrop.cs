using System;
using Microsoft.UI.Composition;
using Microsoft.UI.Composition.SystemBackdrops;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media;
using WinRT;

namespace TouchAssistant.UI;

// Keep transient panels' material active from the very first presented frame.
internal sealed class HintBackdrop : SystemBackdrop
{
    private IDisposable? backdropActivity;
    private DesktopAcrylicController? controller;
    private SystemBackdropConfiguration? configuration;
    private XamlRoot? connectedRoot;
    private ICompositionSupportsSystemBackdrop? connectedTarget;
    private BackdropTarget? controllerTarget;
    private sealed class BackdropTarget : ICompositionSupportsSystemBackdrop
    {
        private readonly Action<Windows.UI.Composition.CompositionBrush?> changed;
        private Windows.UI.Composition.CompositionBrush? brush;
        public BackdropTarget(Action<Windows.UI.Composition.CompositionBrush?> changed)=>this.changed=changed;
        public Windows.UI.Composition.CompositionBrush SystemBackdrop{get=>brush!;set{brush=value;changed(value);}}
    }
    internal bool LightTint {get;init;}
    private Windows.UI.Composition.CompositionMaskBrush? opacityBrush;
    private Windows.UI.Composition.CompositionColorBrush? opacityMask;
    private Windows.UI.Composition.CompositionVisualSurface? maskSurface;
    private Windows.UI.Composition.CompositionSurfaceBrush? maskSurfaceBrush;
    private Windows.UI.Composition.SpriteVisual? maskVisual;
    private float opacity=1;
    internal void SetOpacity(double value){opacity=(float)Math.Clamp(value,0,1);ApplyOpacity();}
    private void ApplyOpacity()
    {
        if(connectedTarget==null||controllerTarget?.SystemBackdrop is not {} source)return;
        if(opacityBrush==null&&opacity>=1){connectedTarget.SystemBackdrop=source;return;}
        if(opacityBrush==null){
            var compositor=source.Compositor;
            opacityMask=compositor.CreateColorBrush();maskVisual=compositor.CreateSpriteVisual();maskVisual.Size=new(1,1);maskVisual.Brush=opacityMask;
            maskSurface=compositor.CreateVisualSurface();maskSurface.SourceVisual=maskVisual;maskSurface.SourceSize=new(1,1);
            maskSurfaceBrush=compositor.CreateSurfaceBrush(maskSurface);maskSurfaceBrush.Stretch=Windows.UI.Composition.CompositionStretch.Fill;
            opacityBrush=compositor.CreateMaskBrush();opacityBrush.Mask=maskSurfaceBrush;
        }
        opacityBrush.Source=source;connectedTarget.SystemBackdrop=opacityBrush;
        opacityMask!.Color=Windows.UI.Color.FromArgb((byte)Math.Round(opacity*255),255,255,255);
    }
    internal string Diagnostics => $"State={controller?.State}; Theme={configuration?.Theme}; Tint={controller?.TintOpacity}; Luminosity={controller?.LuminosityOpacity}; Alpha={opacity}; Active={configuration?.IsInputActive}; HighContrast={configuration?.IsHighContrast}; AdvancedEffects={new Windows.UI.ViewManagement.UISettings().AdvancedEffectsEnabled}; EnergySaver={Windows.System.Power.PowerManager.EnergySaverStatus}";
    protected override void OnTargetConnected(ICompositionSupportsSystemBackdrop target, XamlRoot root)
    {
        if(backdropActivity!=null)Native.Win32.RecordGraphicsReleaseFailure();
        else backdropActivity=Ui.EnterBackdrop();
        if(backdropActivity==null){Native.Win32.RecordGraphicsReleaseFailure();return;}
        try{
        base.OnTargetConnected(target, root);
        _ = GetDefaultSystemBackdropConfiguration(target, root);
        connectedRoot = root;
        connectedTarget = target;
        if (root.Content is FrameworkElement content) content.ActualThemeChanged += ContentThemeChanged;
        // Own the policy object: mutating WinUI's default object from its change
        // callback can reenter theme propagation and invalidate the target.
        configuration = new SystemBackdropConfiguration { IsInputActive = true };
        Refresh();
        if (!DesktopAcrylicController.IsSupported()) return;
        controller = new DesktopAcrylicController { Kind = DesktopAcrylicKind.Thin };
        // The controller can replace its brush after theme/policy changes. Keep its
        // target separate so a later replacement cannot discard our alpha mask.
        controllerTarget=new BackdropTarget(brush=>{if(brush==null){if(connectedTarget!=null)connectedTarget.SystemBackdrop=null!;}else ApplyOpacity();});
        controller.AddSystemBackdropTarget(controllerTarget);
        controller.SetSystemBackdropConfiguration(configuration);
        Refresh();
        }catch{Native.Win32.RecordGraphicsReleaseFailure();throw;}
    }
    protected override void OnDefaultSystemBackdropConfigurationChanged(ICompositionSupportsSystemBackdrop target, XamlRoot root)
    {
        // The base implementation throws E_INVALIDARG for transient window targets
        // during theme changes. This override owns and updates its configuration.
        Refresh();
    }
    internal void Refresh()
    {
        if (configuration == null || connectedRoot == null) return;
        configuration.IsInputActive = true;
        configuration.Theme = connectedRoot.Content is FrameworkElement element && element.ActualTheme == ElementTheme.Dark ? SystemBackdropTheme.Dark : SystemBackdropTheme.Light;
        configuration.IsHighContrast = new Windows.UI.ViewManagement.AccessibilitySettings().HighContrast;
        if(LightTint&&controller!=null){controller.TintColor=Windows.UI.Color.FromArgb(255,24,24,28);controller.TintOpacity=.35f;controller.LuminosityOpacity=.2f;}
        ApplyOpacity();
        // Use the system's Thin acrylic recipe, including its theme-dependent
        // tint and accessibility / power-policy fallback.
    }
    internal void PrepareForShow()
    {
        // Keep the same compositor target alive across reveal/hide. Removing it
        // during a visible frame briefly exposes the unpainted window surface.
        Refresh();
    }
    private void ContentThemeChanged(FrameworkElement sender, object args) => Refresh();
    protected override void OnTargetDisconnected(ICompositionSupportsSystemBackdrop target)
    {
        try{
        if (connectedRoot?.Content is FrameworkElement content) content.ActualThemeChanged -= ContentThemeChanged;
        connectedRoot = null; connectedTarget = null; configuration = null;
        if(controllerTarget!=null)controller?.RemoveSystemBackdropTarget(controllerTarget);controllerTarget=null;controller?.Dispose(); controller = null;
        opacityBrush?.Dispose();opacityBrush=null;opacityMask?.Dispose();opacityMask=null;
        maskSurfaceBrush?.Dispose();maskSurfaceBrush=null;maskSurface?.Dispose();maskSurface=null;maskVisual?.Dispose();maskVisual=null;
        base.OnTargetDisconnected(target);
        }catch{Native.Win32.RecordGraphicsReleaseFailure();throw;}
        finally{backdropActivity?.Dispose();backdropActivity=null;}
    }
}
