using System;
using Microsoft.UI.Composition;
using Microsoft.UI.Composition.SystemBackdrops;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media;
using WinRT;
using TouchAssistant.Models;
using TouchAssistant.Native;

namespace TouchAssistant.UI;

// Keep transient panels' material active from the very first presented frame.
internal sealed class PanelBackdrop : SystemBackdrop
{
    private IDisposable? backdropActivity;
    private readonly SettingsStore? settings;
    private readonly string group;
    private PanelMaterial? appliedMaterial;private Windows.UI.ViewManagement.UISettings? effectsSettings;
    private PanelAtriumBridge? atrium;
    private Windows.UI.Composition.CompositionSurfaceBrush? atriumBrush;
    private PanelMaterial? atriumAttempt;
    private nint shownPanel;
    // Called only by the actual original panel after its HWND is shown.
    // The ordinary acrylic brush is also the same-compositor fallback.
    internal void PanelShown(nint hwnd){
        if(WallpaperOnly||!Settings.SupportsAtrium(group))return;
        if(shownPanel!=hwnd){PanelHidden();shownPanel=hwnd;atriumAttempt=null;}
        Refresh();
    }
    internal void PanelGeometryChanged(){if(atrium!=null)PanelAtriumBridge.Schedule();}
    internal void PanelHidden(){
        shownPanel=0;atriumAttempt=null;StopAtrium();
    }
    private void StopAtrium(){
        var old=atrium;atrium=null;
        if(old!=null)old.Dispose();
        else if(atriumBrush!=null)ApplyAtriumBrush(null);
    }
    private void ApplyAtriumBrush(Windows.UI.Composition.CompositionSurfaceBrush? brush){
        var previous=atriumBrush;atriumBrush=brush;ApplyOpacity();
        if(previous!=null&&!Equals(previous,brush)){
            if(opacityBrush!=null&&Equals(opacityBrush.Source,previous))opacityBrush.Source=null;
            foreach(var resource in retiredMasks)
                if(resource is Windows.UI.Composition.CompositionMaskBrush mask&&Equals(mask.Source,previous))mask.Source=null;
        }
    }
    private void SyncAtrium(){
        var selected=settings?.Value.AtriumFor(group);
        bool allowed=PanelAtriumBridge.AcceptanceChoiceAvailable&&shownPanel!=0&&!WallpaperOnly&&selected.HasValue&&Win32.IsWindowVisible(shownPanel)&&
            configuration?.IsHighContrast==false&&(effectsSettings??=new Windows.UI.ViewManagement.UISettings()).AdvancedEffectsEnabled;
        if(!allowed){StopAtrium();atriumAttempt=null;return;}
        if(atriumAttempt==selected)return;
        StopAtrium();
        var source=controllerTarget?.SystemBackdrop;
        if(source==null)return; // wait for actual compositor brush
        atriumAttempt=selected;
        var model=settings!.Value;
        atrium=PanelAtriumBridge.TryAttach(shownPanel,group,selected!.Value,source.Compositor,model.CustomGlass,
            (float)(group=="ControlCenter"?model.ControlCenterCornerRadius:8),
            ApplyAtriumBrush,
            ()=>{atrium=null;});
    }
    private bool switchingMaterial;
    private Microsoft.UI.Dispatching.DispatcherQueue? dispatcher;
    internal PanelBackdrop(SettingsStore? settings=null,string group="ControlCenter"){this.settings=settings;this.group=group;}
    private CenterAppearance? centerAppearance;
    private void SettingsChanged()
    {
        if(group!="ControlCenter"){dispatcher?.TryEnqueue(Refresh);return;}
        dispatcher?.TryEnqueue(()=>{
            if(settings==null||connectedRoot==null)return;
            if(centerAppearance!=CenterAppearance.Read(settings.Value))Refresh();
        });
    }
    private DesktopAcrylicController? controller;
    private MicaController? wallpaperController;
    internal bool WallpaperOnly {get;init;}
    private SystemBackdropConfiguration? configuration;
    private XamlRoot? connectedRoot;private FrameworkElement? themeContent;
    private ICompositionSupportsSystemBackdrop? connectedTarget;
    private BackdropTarget? controllerTarget,acrylicTarget,micaTarget;
    private sealed class BackdropTarget : ICompositionSupportsSystemBackdrop
    {
        private readonly Action<Windows.UI.Composition.CompositionBrush?> changed;
        private Windows.UI.Composition.CompositionBrush? brush;
        public BackdropTarget(Action<Windows.UI.Composition.CompositionBrush?> changed)=>this.changed=changed;
        public Windows.UI.Composition.CompositionBrush SystemBackdrop{get=>brush!;set{brush=value;changed(value);}}
    }
    internal bool LightTint {get;init;}
    internal bool PreserveAcrylicOpacity {get;init;}
    internal float TintOpacityOverride {get;init;}=-1;
    internal float LuminosityOpacityOverride {get;init;}=-1;
    private Windows.UI.Composition.Compositor? fallbackCompositor;
    private bool fallbackAttempted;
    private Windows.UI.Composition.CompositionBrush? transparentFallback;
    private Windows.UI.Composition.CompositionColorBrush? solidFallback;
    private Windows.UI.Composition.CompositionMaskBrush? opacityBrush;
    private Windows.UI.Composition.CompositionColorBrush? opacityMask;
    private Windows.UI.Composition.CompositionVisualSurface? maskSurface;
    private Windows.UI.Composition.CompositionSurfaceBrush? maskSurfaceBrush;
    private Windows.UI.Composition.ContainerVisual? maskVisual;
    private Windows.UI.Composition.CompositionRoundedRectangleGeometry? roundedGeometry;
    private readonly System.Collections.Generic.List<IDisposable> retiredMasks=new();
    private bool roundedMask;
    private System.Numerics.Vector2 maskHostSize,maskContentSize;
    private float maskRadius;
    internal void SetRoundedBounds(double hostWidth,double hostHeight,double width,double height,double scale,double radius=10)
    {
        roundedMask=true;maskHostSize=new((float)(hostWidth*scale),(float)(hostHeight*scale));maskContentSize=new((float)(width*scale),(float)(height*scale));maskRadius=(float)(radius*scale);ApplyOpacity();
    }
    private float opacity=1;
    internal void SetOpacity(double value){float next=(float)Math.Clamp(value,0,1);if(Math.Abs(next-opacity)<.0001f)return;opacity=next;ApplyOpacity();}
    // Only panels actually needing a transparent or unavailable-material fallback
    // allocate the extra compositor. Preserve the previous brush colors and lifetime.
    private bool EnsureTransparentFallback()
    {
        if(!fallbackAttempted){
            fallbackAttempted=true;
            try{
                fallbackCompositor=new Windows.UI.Composition.Compositor();
                transparentFallback=fallbackCompositor.CreateColorBrush(WallpaperOnly?Windows.UI.Color.FromArgb(255,32,32,32):Windows.UI.Color.FromArgb(0,0,0,0));
            }catch{
                transparentFallback=null;
                fallbackCompositor?.Dispose();fallbackCompositor=null;
            }
        }
        return transparentFallback!=null;
    }
    private void ApplyOpacity()
    {
        if(connectedTarget==null)return;
        if(!PreserveAcrylicOpacity&&opacity<.999&&EnsureTransparentFallback()){try{connectedTarget.SystemBackdrop=transparentFallback!;}catch{}return;}
        if((atriumBrush??(appliedMaterial==PanelMaterial.Solid&&!WallpaperOnly?solidFallback:controllerTarget?.SystemBackdrop??solidFallback)) is not {} source){if(EnsureTransparentFallback())connectedTarget.SystemBackdrop=transparentFallback!;return;}
        if(opacityBrush==null&&opacity>=1&&!roundedMask){connectedTarget.SystemBackdrop=source;return;}
        // Controllers may replace the initial color brush with an effect brush
        // from another compositor. Composition graphs cannot cross that boundary.
        // Retain the old graph until disconnect, since DWM may still present it.
        if(opacityBrush!=null&&(!source.Compositor.Equals(opacityBrush.Compositor)||(roundedMask&&roundedGeometry==null))){
            foreach(var resource in new IDisposable?[]{opacityBrush,opacityMask,maskSurfaceBrush,maskSurface,maskVisual,roundedGeometry})if(resource!=null)retiredMasks.Add(resource);
            opacityBrush=null;opacityMask=null;maskSurfaceBrush=null;maskSurface=null;maskVisual=null;roundedGeometry=null;
        }
        if(opacityBrush==null){
            var compositor=source.Compositor;
            opacityMask=compositor.CreateColorBrush();
            if(roundedMask){
                var visual=compositor.CreateShapeVisual();
                roundedGeometry=compositor.CreateRoundedRectangleGeometry();var shape=compositor.CreateSpriteShape(roundedGeometry);shape.FillBrush=opacityMask;visual.Shapes.Add(shape);maskVisual=visual;
            }
            else{var visual=compositor.CreateSpriteVisual();visual.Brush=opacityMask;maskVisual=visual;}
            maskSurface=compositor.CreateVisualSurface();maskSurface.SourceVisual=maskVisual;
            maskSurfaceBrush=compositor.CreateSurfaceBrush(maskSurface);maskSurfaceBrush.Stretch=Windows.UI.Composition.CompositionStretch.Fill;
            opacityBrush=compositor.CreateMaskBrush();opacityBrush.Mask=maskSurfaceBrush;
        }
        if(WallpaperOnly&&Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--glass-overview-check"))System.IO.File.AppendAllText(System.IO.Path.Combine(AppContext.BaseDirectory,"glass-overview-check.txt"),$"Mask: SameCompositor={source.Compositor.Equals(opacityBrush.Compositor)}; Source={source.GetType().Name}; Opacity={opacity}\n");
        opacityBrush.Source=source;connectedTarget.SystemBackdrop=opacityBrush;
        maskVisual!.Size=roundedMask?maskHostSize:new(1,1);maskSurface!.SourceSize=maskVisual.Size;
        if(roundedGeometry!=null){
            roundedGeometry.Offset=(maskHostSize-maskContentSize)/2;
            roundedGeometry.Size=maskContentSize;roundedGeometry.CornerRadius=new(maskRadius);
        }
        opacityMask!.Color=Windows.UI.Color.FromArgb((byte)Math.Round(opacity*255),255,255,255);
    }
    internal string Diagnostics => $"Material={appliedMaterial}; State={controller?.State}; Theme={configuration?.Theme}; Tint={controller?.TintOpacity}; Luminosity={controller?.LuminosityOpacity}; Alpha={opacity}; Active={configuration?.IsInputActive}; HighContrast={configuration?.IsHighContrast}; AdvancedEffects={new Windows.UI.ViewManagement.UISettings().AdvancedEffectsEnabled}; EnergySaver={Windows.System.Power.PowerManager.EnergySaverStatus}";
    protected override void OnTargetConnected(ICompositionSupportsSystemBackdrop target, XamlRoot root)
    {
        if(backdropActivity!=null)Win32.RecordGraphicsReleaseFailure();
        else backdropActivity=Ui.EnterBackdrop();
        if(backdropActivity==null){Win32.RecordGraphicsReleaseFailure();return;}
        try{
        base.OnTargetConnected(target, root);
        _ = GetDefaultSystemBackdropConfiguration(target, root);
        connectedRoot = root;
        connectedTarget = target;
        dispatcher=Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread();if(settings!=null)settings.Changed+=SettingsChanged;
        root.Changed+=RootChanged;
        themeContent=root.Content as FrameworkElement;if(themeContent!=null)themeContent.ActualThemeChanged+=ContentThemeChanged;
        // Own the policy object: mutating WinUI's default object from its change
        // callback can reenter theme propagation and invalidate the target.
        configuration = new SystemBackdropConfiguration { IsInputActive = true };
        Refresh();
        }catch{Win32.RecordGraphicsReleaseFailure();throw;}
    }
    private void EnsureMaterial()
    {
        var material=settings?.Value.MaterialFor(group)??PanelMaterial.Acrylic;
        if(appliedMaterial==material||switchingMaterial)return;
        switchingMaterial=true;
        try{
            appliedMaterial=material;
            if(WallpaperOnly||material==PanelMaterial.Mica){
                if(wallpaperController==null&&MicaController.IsSupported()){
                    micaTarget=new BackdropTarget(_=>{if(!switchingMaterial&&ReferenceEquals(controllerTarget,micaTarget))ApplyOpacity();});
                    wallpaperController=new MicaController{Kind=MicaKind.Base};
                    if(WallpaperOnly){wallpaperController.TintColor=Windows.UI.Color.FromArgb(255,24,24,28);wallpaperController.TintOpacity=0;wallpaperController.LuminosityOpacity=0;}
                    wallpaperController.AddSystemBackdropTarget(micaTarget);wallpaperController.SetSystemBackdropConfiguration(configuration!);
                }
                controllerTarget=micaTarget;
            }else{
                if(controller==null&&DesktopAcrylicController.IsSupported()){
                    acrylicTarget=new BackdropTarget(_=>{if(!switchingMaterial&&ReferenceEquals(controllerTarget,acrylicTarget))Refresh();});
                    controller=new DesktopAcrylicController{Kind=DesktopAcrylicKind.Thin};controller.AddSystemBackdropTarget(acrylicTarget);controller.SetSystemBackdropConfiguration(configuration!);
                }
                controllerTarget=acrylicTarget;
            }
        }finally{switchingMaterial=false;}
    }
    protected override void OnDefaultSystemBackdropConfigurationChanged(ICompositionSupportsSystemBackdrop target, XamlRoot root)
    {
        // The base implementation throws E_INVALIDARG for transient window targets
        // during theme changes. This override owns and updates its configuration.
        Refresh();
    }
    private bool refreshing;
    internal void Refresh(){if(refreshing)return;refreshing=true;try{RefreshCore();}finally{refreshing=false;}}
    private void RefreshCore()
    {
        if (configuration == null || connectedRoot == null) return;
        if(group=="ControlCenter"&&settings!=null)centerAppearance=CenterAppearance.Read(settings.Value);
        EnsureMaterial();
        // The brush must belong to the same compositor as the connected target.
        // A brush created from a standalone Compositor can be accepted once and
        // then fail to appear after switching back to Solid.
        var backdropSource=controllerTarget?.SystemBackdrop;
        if(backdropSource!=null&&(solidFallback==null||!solidFallback.Compositor.Equals(backdropSource.Compositor)))
        {
            solidFallback?.Dispose();
            solidFallback=backdropSource.Compositor.CreateColorBrush(Windows.UI.Color.FromArgb(255,32,32,32));
        }
        configuration.IsInputActive = true;
        configuration.Theme = connectedRoot.Content is FrameworkElement element && element.ActualTheme == ElementTheme.Dark ? SystemBackdropTheme.Dark : SystemBackdropTheme.Light;
        configuration.IsHighContrast = new Windows.UI.ViewManagement.AccessibilitySettings().HighContrast;
        if(solidFallback!=null)solidFallback.Color=configuration.Theme==SystemBackdropTheme.Dark?Windows.UI.Color.FromArgb(255,32,32,32):Windows.UI.Color.FromArgb(255,243,243,243);
        if(LightTint&&controller!=null){controller.TintColor=Windows.UI.Color.FromArgb(255,24,24,28);controller.TintOpacity=.35f;controller.LuminosityOpacity=.2f;}
        if(controller!=null){if(TintOpacityOverride>=0)controller.TintOpacity=TintOpacityOverride;if(LuminosityOpacityOverride>=0)controller.LuminosityOpacity=LuminosityOpacityOverride;}
        ApplyOpacity();
        SyncAtrium();
        // Use the system's Thin acrylic recipe, including its theme-dependent
        // tint and accessibility / power-policy fallback.
    }
    internal void PrepareForShow()
    {
        // Keep the same compositor target alive across reveal/hide. Removing it
        // during a visible frame briefly exposes the unpainted window surface.
        Refresh();
    }
    private (double W,double H,double Scale) lastRoot;
    private void RootChanged(XamlRoot sender,XamlRootChangedEventArgs args){var next=(sender.Size.Width,sender.Size.Height,sender.RasterizationScale);if(next==lastRoot)return;lastRoot=next;Refresh();}
    private void ContentThemeChanged(FrameworkElement sender, object args) => Refresh();
    protected override void OnTargetDisconnected(ICompositionSupportsSystemBackdrop target)
    {
        try{
        PanelHidden();
        if(connectedRoot!=null)connectedRoot.Changed-=RootChanged;
        if(themeContent!=null)themeContent.ActualThemeChanged-=ContentThemeChanged;themeContent=null;
        if(settings!=null)settings.Changed-=SettingsChanged;dispatcher=null;appliedMaterial=null;
        connectedRoot = null; connectedTarget = null; configuration = null;
        if(acrylicTarget!=null)controller?.RemoveSystemBackdropTarget(acrylicTarget);if(micaTarget!=null)wallpaperController?.RemoveSystemBackdropTarget(micaTarget);acrylicTarget=micaTarget=null;wallpaperController?.Dispose();wallpaperController=null;controllerTarget=null;controller?.Dispose(); controller = null;
        solidFallback?.Dispose();solidFallback=null;
        opacityBrush?.Dispose();opacityBrush=null;opacityMask?.Dispose();opacityMask=null;transparentFallback?.Dispose();transparentFallback=null;
        maskSurfaceBrush?.Dispose();maskSurfaceBrush=null;maskSurface?.Dispose();maskSurface=null;maskVisual?.Dispose();maskVisual=null;
        roundedGeometry?.Dispose();roundedGeometry=null;
        foreach(var resource in retiredMasks)resource.Dispose();retiredMasks.Clear();
        base.OnTargetDisconnected(target);
        }catch{Win32.RecordGraphicsReleaseFailure();throw;}
        finally{
            try{fallbackCompositor?.Dispose();}
            catch{Win32.RecordGraphicsReleaseFailure();throw;}
            finally{fallbackCompositor=null;fallbackAttempted=false;backdropActivity?.Dispose();backdropActivity=null;}
        }
    }
}
