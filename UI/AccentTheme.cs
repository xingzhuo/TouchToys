using System;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media;
using TouchAssistant.Models;
namespace TouchAssistant.UI;

internal sealed class AccentTheme : IDisposable
{
#if DEBUG
    internal static Action<string>? DebugMemorySample;
    private static void StartupProbe(string stage)=>DebugMemorySample?.Invoke("accent: "+stage);
#endif
    private readonly SettingsStore store;
    private readonly Windows.UI.ViewManagement.UISettings system = new();
    private readonly Microsoft.UI.Dispatching.DispatcherQueue queue;
    private bool resourcesApplied;
#if DEBUG
    internal int ResourceApplyCount {get;private set;}
#endif
    public static SolidColorBrush Brush { get; } = new(Microsoft.UI.Colors.DodgerBlue);

    public static Windows.UI.Color Color => Brush.Color;
    public static event Action? Changed;
    public static Windows.UI.Color Parse(string value) { value = Settings.NormalizeColor(value, "#FFFFFF"); return Windows.UI.Color.FromArgb(255, Convert.ToByte(value.Substring(1,2),16), Convert.ToByte(value.Substring(3,2),16), Convert.ToByte(value.Substring(5,2),16)); }
    public AccentTheme(SettingsStore settings) {
        store = settings; queue = Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread();
#if DEBUG
        StartupProbe("UISettings and dispatcher");
#endif
        store.Changed += Update; system.ColorValuesChanged += SystemChanged;
#if DEBUG
        StartupProbe("event subscriptions");
#endif
        Update();
#if DEBUG
        StartupProbe("resources applied");
#endif
    }
    private void SystemChanged(Windows.UI.ViewManagement.UISettings sender, object args) => queue.TryEnqueue(Update);
    private void Update() { var color = store.Value.UseSystemAccent ? system.GetColorValue(Windows.UI.ViewManagement.UIColorType.Accent) : Parse(store.Value.AccentColor); bool changed = Brush.Color != color; if(resourcesApplied&&!changed)return; Brush.Color = color; var resources = Application.Current.Resources; resources["AppAccentBrush"] = Brush; foreach (var name in new[] { "SystemAccentColor", "SystemAccentColorLight1", "SystemAccentColorLight2", "SystemAccentColorLight3", "SystemAccentColorDark1", "SystemAccentColorDark2", "SystemAccentColorDark3" }) resources[name] = color; foreach (var name in new[] { "AccentFillColorDefaultBrush", "AccentFillColorSecondaryBrush", "AccentFillColorTertiaryBrush", "SliderTrackValueFill", "ToggleSwitchFillOn" }) resources[name] = Brush; resourcesApplied=true;
#if DEBUG
        ResourceApplyCount++;
#endif
        if(changed) Changed?.Invoke(); }
    public void Dispose() { store.Changed -= Update; system.ColorValuesChanged -= SystemChanged; }
}

